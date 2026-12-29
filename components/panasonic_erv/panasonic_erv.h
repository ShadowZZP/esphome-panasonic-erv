#pragma once
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/components/uart/uart.h"
#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace panasonic_erv {

// Panasonic ERV (FY-25ZDP1C) CN12 private protocol — bring-up / debug component.
// Frame: A5 A5 5A 5A | b5 b6 (seq/cksum) | op obj | payload...
// See PROTOCOL.md.  v1 is intentionally debug-first: listen-only by default,
// everything TX-gated, with raw-hex injection so the checksum can be nailed on the bench.
class PanasonicErv : public Component, public uart::UARTDevice {
 public:
  // --- config setters (codegen) ---
  void set_tx_enable(bool e) { tx_enable_ = e; }
  void set_cksum_base(uint16_t b) { cksum_base_ = static_cast<uint16_t>(b); }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // --- HA-callable actions (from YAML lambdas) ---
  void set_tx(bool e);                       // master TX gate (SAFETY)
  void set_auto_keepalive(bool e) { auto_keepalive_ = e; }
  void send_command(int run, int mode, int fan);  // -1 in any field => FF (don't change)
  void inject_hex(const std::string &s);     // raw frame injection for bench tests
  void send_registration();                  // replay captured boot handshake
  void send_poll();                          // one keepalive poll

  // --- getters for template sensors ---
  int power() const { return power_; }
  int mode() const { return mode_; }
  int fan() const { return fan_; }
  // True once any in-flight command has settled (debounce done + board had time to echo it back).
  // The HA state-push interval gates on this so it never reverts the optimistic UI mid-command.
  bool sync_settled() const { return !pend_ && (millis() - last_cmd_ms_) > 2500; }
  bool status_recent() const { return have_status_ && millis() - received_status_ms_ < STATUS_TIMEOUT_MS; }
  uint32_t rx_count() const { return rx_count_; }
  uint32_t tx_count() const { return tx_count_; }
  std::string last_rx() const { return last_rx_; }
  std::string last_tx() const { return last_tx_; }

 protected:
  static constexpr uint32_t STATUS_TIMEOUT_MS = 10000;
  void emit_frame_();
  void parse_(const std::vector<uint8_t> &f);
  void transmit_command_(int run, int mode, int fan);  // build + send the 66 B command NOW
  void flush_command_();                                // debounce flush: dedup vs board state, then send
  void tx_(const std::vector<uint8_t> &b, const char *tag);        // dynamic frames (cmd / inject)
  void tx_bytes_(const uint8_t *data, size_t len, const char *tag,
                 bool verbose = false);  // zero-alloc path for const frames; verbose => VERBOSE log
  uint16_t cksum16_(const std::vector<uint8_t> &pl);
  static std::string hex_(const uint8_t *b, size_t n);
  static std::vector<uint8_t> unhex_(const std::string &s);

  bool tx_enable_{false};
  bool auto_keepalive_{true};
  uint16_t cksum_base_{0xC0BA};

  std::vector<uint8_t> rx_;
  uint32_t last_byte_ms_{0};
  uint32_t t_poll_{0};
  uint32_t t_a4_{0};
  uint32_t last_status_ms_{0};  // watchdog only: also seeded on registration
  uint32_t received_status_ms_{0};
  bool have_status_{false};
  bool registered_{false};

  // command coalescing/debounce (protects the bus+panel from HomeKit/HA slider floods)
  int pend_run_{-1};
  int pend_mode_{-1};
  int pend_fan_{-1};
  bool pend_{false};
  uint32_t pend_ms_{0};
  uint32_t last_cmd_ms_{0};  // last real command TX; HA state-push holds briefly after (no UI revert)

  int power_{-1};
  int mode_{-1};
  int fan_{-1};
  uint32_t rx_count_{0};
  uint32_t tx_count_{0};
  std::string last_rx_;
  std::string last_tx_;
};

}  // namespace panasonic_erv
}  // namespace esphome
