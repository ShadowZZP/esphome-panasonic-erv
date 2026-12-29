#include "panasonic_erv.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cstdio>

namespace esphome {
namespace panasonic_erv {

static const char *const TAG = "panasonic_erv";

// Captured constant frames, replayed verbatim (see PROTOCOL.md). Kept as static
// arrays so the hot keepalive/poll path does no runtime hex-parsing or heap churn.
static const uint8_t FRAME_PREAMBLE[4] = {0xA5, 0xA5, 0x5A, 0x5A};
static const uint8_t FRAME_POLL[] = {0xA5, 0xA5, 0x5A, 0x5A, 0xB9, 0xC0, 0x01, 0x0B, 0x00, 0x00, 0x00, 0x00};
static const uint8_t FRAME_KEEPALIVE[] = {0xA5, 0xA5, 0x5A, 0x5A, 0xA4, 0xC1, 0xEC, 0x03,
                                          0x02, 0x00, 0x00, 0x00, 0x03, 0x03};  // == reg line 4
static const uint8_t REG_IN[] = {0xA5, 0xA5, 0x5A, 0x5A, 0xBC, 0xC0, 0x04, 0x0B, 0x00, 0x00, 0x00, 0x00};
static const uint8_t REG_1[] = {0xA5, 0xA5, 0x5A, 0x5A, 0x9E, 0xC1, 0xEC, 0x03, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00};
static const uint8_t REG_2[] = {0xA5, 0xA5, 0x5A, 0x5A, 0x9F, 0xC1, 0xEC, 0x03, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00};
static const uint8_t REG_3[] = {0xA5, 0xA5, 0x5A, 0x5A, 0xA0, 0xC1, 0xEC, 0x03, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00};

// Framer timing. Frames are delimited primarily by the A5 A5 5A 5A preamble; this idle
// gap is only the fallback to flush the LAST frame before a long silence. It must be well
// above worst-case loop jitter: the board streams a frame continuously (~1ms/byte) but our
// loop() reads it in batches up to ~20ms apart under WiFi+log load. 4ms chopped the 66-byte
// status frame into pieces (parse failed); 60ms keeps it whole. The preamble splitter still
// separates any back-to-back frames that fall inside this window.
static const uint32_t FRAME_GAP_MS = 60;
static const size_t RX_RUNAWAY = 128;  // full status frame is ~66 B; headroom before garbage guard
// Coalesce window for user commands: a HomeKit/HA speed slider drag fires a burst of
// set_percentage calls; we send only the final, settled command this long after the last one.
static const uint32_t CMD_DEBOUNCE_MS = 400;

void PanasonicErv::setup() {
  this->rx_.reserve(RX_RUNAWAY + 4);
  ESP_LOGI(TAG, "Panasonic ERV CN12 up. tx_enable=%s", tx_enable_ ? "ON (driving bus)" : "OFF (listen-only, safe)");
}

void PanasonicErv::dump_config() {
  ESP_LOGCONFIG(TAG, "Panasonic ERV CN12:");
  ESP_LOGCONFIG(TAG, "  tx_enable(boot)=%s  cksum_base=0x%04X", tx_enable_ ? "ON" : "OFF", cksum_base_);
  this->check_uart_settings(9600, 1, uart::UART_CONFIG_PARITY_NONE, 8);
}

void PanasonicErv::loop() {
  // ---- RX: accumulate bytes, split frames on a fresh preamble OR an idle gap ----
  // The preamble split keeps framing correct even if loop() stalls (WiFi/API) and several
  // frames pile up in the UART FIFO: a time-gap alone can't separate them, but each frame
  // still begins with A5 A5 5A 5A.
  uint8_t b;
  while (this->available()) {
    if (!this->read_byte(&b))
      break;
    const uint32_t now = millis();
    if (!rx_.empty() && (now - last_byte_ms_) > FRAME_GAP_MS)
      this->emit_frame_();
    last_byte_ms_ = now;
    rx_.push_back(b);

    const size_t n = rx_.size();
    if (n > 4 && rx_[n - 4] == 0xA5 && rx_[n - 3] == 0xA5 && rx_[n - 2] == 0x5A && rx_[n - 1] == 0x5A) {
      rx_.resize(n - 4);          // the preamble belongs to the NEXT frame
      this->emit_frame_();        // flush what came before it
      rx_.assign(FRAME_PREAMBLE, FRAME_PREAMBLE + 4);
    } else if (n > RX_RUNAWAY) {  // garbage guard
      this->emit_frame_();
    }
  }
  if (!rx_.empty() && (millis() - last_byte_ms_) > (FRAME_GAP_MS + 2))
    this->emit_frame_();

  // Expire even in listen-only mode so a full millis() wrap cannot revive stale status.
  if (have_status_ && !this->status_recent())
    have_status_ = false;

  // ---- command coalescing: fire the settled command once the slider/burst has stopped ----
  if (pend_ && (millis() - pend_ms_) >= CMD_DEBOUNCE_MS)
    this->flush_command_();

  // ---- TX: registration + keepalive, only when explicitly enabled ----
  if (tx_enable_ && auto_keepalive_) {
    const uint32_t now = millis();
    if (!registered_) {
      this->send_registration();
      registered_ = true;
      t_poll_ = now;
      t_a4_ = now;
      last_status_ms_ = now;  // grace window for the board's status to start flowing
    }
    if (now - t_poll_ >= 2000) {
      t_poll_ = now;
      this->send_poll();
    }
    if (now - t_a4_ >= 6000) {
      t_a4_ = now;
      this->tx_bytes_(FRAME_KEEPALIVE, sizeof(FRAME_KEEPALIVE), "keepalive", true);
    }
    // Watchdog: status normally arrives every ~2s. If it dries up for >10s the board rebooted
    // or dropped us — re-register so we recover even when the ESP itself never restarted.
    if (registered_ && (now - last_status_ms_) > STATUS_TIMEOUT_MS) {
      ESP_LOGW(TAG, "status timeout %us — re-registering", (unsigned) ((now - last_status_ms_) / 1000));
      registered_ = false;
    }
  }
}

void PanasonicErv::emit_frame_() {
  if (rx_.empty())
    return;
  rx_count_++;
  // Per-frame hex is DEBUG-only: at INFO (production) we skip building a std::string for every
  // ~2 s status heartbeat — pure CPU/heap saving with no functional loss (parse_ needs no hex).
  // Raise logger level to DEBUG + OTA to see raw frames again. Dedupe so only CHANGES hit DEBUG.
#if ESPHOME_LOG_LEVEL >= ESPHOME_LOG_LEVEL_DEBUG
  std::string h = hex_(rx_.data(), rx_.size());
  if (h != last_rx_)
    ESP_LOGD(TAG, "RX  %s", h.c_str());
  else
    ESP_LOGV(TAG, "RX  %s", h.c_str());
  last_rx_ = std::move(h);
#endif
  this->parse_(rx_);
  rx_.clear();
}

// Main-board status frame:  A5 A5 5A 5A b5 b6 03 0B 36 00 00 00 RUN MODE FAN ... (66 B total)
void PanasonicErv::parse_(const std::vector<uint8_t> &f) {
  // Validate the complete length word and RUN. Modes and speeds vary by model.
  if (f.size() == 66 && f[0] == 0xA5 && f[1] == 0xA5 && f[2] == 0x5A && f[3] == 0x5A && f[6] == 0x03 &&
      f[7] == 0x0B && f[8] == 0x36 && f[9] == 0 && f[10] == 0 && f[11] == 0 && f[12] <= 1) {
    const int p = f[12], m = f[13], fn = f[14];
    if (p != power_ || m != mode_ || fn != fan_)  // log only real state transitions
      ESP_LOGI(TAG, "STATUS  power=%d mode=%d fan=%d", p, m, fn);
    power_ = p;
    mode_ = m;
    fan_ = fn;
    received_status_ms_ = millis();
    have_status_ = true;
    last_status_ms_ = received_status_ms_;  // feed the re-registration watchdog
  }
}

void PanasonicErv::set_tx(bool e) {
  tx_enable_ = e;
  if (e) {
    ESP_LOGW(TAG, "TX ENABLED — driving the bus. The OEM WiFi module must be UNPLUGGED!");
    registered_ = false;  // (re)send registration handshake on enable
  } else {
    ESP_LOGW(TAG, "TX disabled (listen-only).");
  }
}

void PanasonicErv::tx_(const std::vector<uint8_t> &b, const char *tag) { this->tx_bytes_(b.data(), b.size(), tag); }

void PanasonicErv::tx_bytes_(const uint8_t *data, size_t len, const char *tag, bool verbose) {
  if (!tx_enable_) {
    ESP_LOGW(TAG, "TX blocked (tx_enable OFF) [%s] %s", tag, hex_(data, len).c_str());
    return;
  }
  this->write_array(data, len);
  this->flush();
  tx_count_++;
  // Frame-level hex is DEBUG-only: building it for every 2 s poll / 6 s keepalive is wasted work
  // at INFO. Compiled out unless the logger is raised to DEBUG (then OTA'd) for troubleshooting.
#if ESPHOME_LOG_LEVEL >= ESPHOME_LOG_LEVEL_DEBUG
  last_tx_ = hex_(data, len);
  // Repetitive keepalive/poll demoted to VERBOSE; commands/registration stay at DEBUG.
  if (verbose)
    ESP_LOGV(TAG, "TX  [%s] %s", tag, last_tx_.c_str());
  else
    ESP_LOGD(TAG, "TX  [%s] %s", tag, last_tx_.c_str());
#endif
}

// Public command entry: COALESCE rapid requests into one transmission (see CMD_DEBOUNCE_MS).
// A HomeKit/HA speed-slider drag fires a burst of set_percentage calls; queuing here means the
// 9600-baud bus and the unit's panel only ever see the final, settled command. -1 = keep field.
void PanasonicErv::send_command(int run, int mode, int fan) {
  if (run >= 0)
    pend_run_ = run;
  if (mode >= 0)
    pend_mode_ = mode;
  if (fan >= 0)
    pend_fan_ = fan;
  pend_ = true;
  pend_ms_ = millis();
  ESP_LOGD(TAG, "queue run=%d mode=%d fan=%d (debounce %ums)", pend_run_, pend_mode_, pend_fan_,
           (unsigned) CMD_DEBOUNCE_MS);
}

// Flush the coalesced command after the debounce window; dedupe against the board's current
// state so an unchanged target (a redundant power-on, or a slider that landed back on the same
// speed) never reaches the bus.
void PanasonicErv::flush_command_() {
  const int r = pend_run_, m = pend_mode_, f = pend_fan_;
  pend_ = false;
  pend_run_ = pend_mode_ = pend_fan_ = -1;
  const bool change = (r >= 0 && r != power_) || (m >= 0 && m != mode_) || (f >= 0 && f != fan_);
  if (!change) {
    ESP_LOGD(TAG, "cmd coalesced to no-op (r=%d m=%d f=%d vs %d/%d/%d) — skipped", r, m, f, power_, mode_,
             fan_);
    return;
  }
  this->transmit_command_(r, m, f);
}

// Build + send the full 66 B command frame immediately. Payload: 36 00 00 00 [RUN][MODE][FAN]
// + fixed padding/tail (FF = don't-change). Structure learned from real OEM-module captures.
void PanasonicErv::transmit_command_(int run, int mode, int fan) {
  static const uint8_t PL[] = {
      0x36, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF,                                            // 36 00 00 00 RUN MODE FAN
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,        // 13x FF
      0x7F, 0x7F, 0x7F,                                                                     // 7F 7F 7F
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,                                       // 8x FF
      0x7F, 0x7F, 0x7F,                                                                     // 7F 7F 7F
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // 15x FF
      0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x16, 0x00};                               // tail
  std::vector<uint8_t> pl(PL, PL + sizeof(PL));
  if (run >= 0)
    pl[4] = static_cast<uint8_t>(run);
  if (mode >= 0)
    pl[5] = static_cast<uint8_t>(mode);
  if (fan >= 0)
    pl[6] = static_cast<uint8_t>(fan);
  uint16_t ck = this->cksum16_(pl);
  std::vector<uint8_t> f = {0xA5, 0xA5, 0x5A, 0x5A, static_cast<uint8_t>(ck & 0xFF),
                            static_cast<uint8_t>(ck >> 8), 0x02, 0x0B};
  f.insert(f.end(), pl.begin(), pl.end());
  ESP_LOGI(TAG, "CMD  run=%d mode=%d fan=%d (%uB) -> %s", run, mode, fan, (unsigned) f.size(),
           hex_(f.data(), f.size()).c_str());
  this->tx_(f, "cmd");
  last_cmd_ms_ = millis();  // open the sync-hold window so HA state-push won't revert optimistic UI
}

// Checksum (b5,b6) = (cksum_base_ + Σ payload) & 0xFFFF, little-endian. base=0xC0BA was verified
// consistent across 3 real captured commands — it is DETERMINISTIC and content-derived. (The
// per-boot-random b5,b6 is the MAIN BOARD's own status seq, which we only read and ignore.)
// Live-tunable via the "Cksum Base" number if a firmware variant ever differs.
uint16_t PanasonicErv::cksum16_(const std::vector<uint8_t> &pl) {
  uint16_t s = cksum_base_;
  for (uint8_t x : pl)
    s = static_cast<uint16_t>(s + x);
  return s;
}

void PanasonicErv::inject_hex(const std::string &s) {
  std::vector<uint8_t> b = unhex_(s);
  if (b.empty()) {
    ESP_LOGW(TAG, "inject: no hex bytes parsed from '%s'", s.c_str());
    return;
  }
  ESP_LOGI(TAG, "INJECT (%u bytes)", (unsigned) b.size());
  this->tx_(b, "inject");
}

void PanasonicErv::send_poll() { this->tx_bytes_(FRAME_POLL, sizeof(FRAME_POLL), "poll", true); }

void PanasonicErv::send_registration() {
  ESP_LOGI(TAG, "sending registration handshake");
  this->tx_bytes_(REG_IN, sizeof(REG_IN), "reg-in");
  this->tx_bytes_(REG_1, sizeof(REG_1), "reg");
  this->tx_bytes_(REG_2, sizeof(REG_2), "reg");
  this->tx_bytes_(REG_3, sizeof(REG_3), "reg");
  this->tx_bytes_(FRAME_KEEPALIVE, sizeof(FRAME_KEEPALIVE), "reg");
  this->transmit_command_(-1, -1, -1);  // full 66 B init (all-FF); immediate, must not be debounced
}

std::string PanasonicErv::hex_(const uint8_t *b, size_t n) {
  std::string o;
  o.reserve(n * 3);
  char t[4];
  for (size_t i = 0; i < n; i++) {
    snprintf(t, sizeof(t), "%02X", b[i]);
    o += t;
    if (i + 1 < n)
      o += ' ';
  }
  return o;
}

std::vector<uint8_t> PanasonicErv::unhex_(const std::string &s) {
  std::vector<uint8_t> o;
  int hi = -1;
  for (char c : s) {
    int v;
    if (c >= '0' && c <= '9')
      v = c - '0';
    else if (c >= 'a' && c <= 'f')
      v = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
      v = c - 'A' + 10;
    else
      continue;
    if (hi < 0) {
      hi = v;
    } else {
      o.push_back(static_cast<uint8_t>((hi << 4) | v));
      hi = -1;
    }
  }
  return o;
}

}  // namespace panasonic_erv
}  // namespace esphome
