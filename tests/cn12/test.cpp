// Run with sh tests/cn12/run.sh. Only the clock, logging and UART are simulated.
#include "panasonic_erv.h"
#include <cassert>

using Erv = esphome::panasonic_erv::PanasonicErv;
using Bytes = std::vector<uint8_t>;
const Bytes HELLO{0xA5, 0xA5, 0x5A, 0x5A, 0x9D, 0xC1, 0xED, 3, 0, 0, 0, 0};

Bytes status() {
  Bytes f{0xA5, 0xA5, 0x5A, 0x5A, 0, 0, 3, 0x0B, 0x36, 0, 0, 0, 1, 2, 1};
  f.resize(66);
  return f;
}

void tick(Erv &e, uint32_t t) {
  now_ms = t;
  e.loop();
}

void feed(Erv &e, const Bytes &bytes, uint32_t t) {
  e.input.insert(e.input.end(), bytes.begin(), bytes.end());
  tick(e, t);
  tick(e, t + 63);  // idle delimiter
}

int main() {
  Erv e;
  e.setup();
  e.set_tx(true);
  tick(e, 0);
  assert(e.tx_count() == 6 && !e.status_recent());  // initial registration
  feed(e, {1, 2, 3}, 100);
  feed(e, HELLO, 200);
  assert(e.rx_count() == 2 && !e.status_recent());

  uint32_t t = 200;
  for (size_t n = 1; n <= 67; ++n) {
    if (n == 66)
      continue;
    auto f = status();
    f.resize(n);
    feed(e, f, t += 100);
    assert(!e.status_recent() && e.power() == -1);
  }
  for (int i : {0, 1, 2, 3, 6, 7, 8, 9, 10, 11, 12}) {
    auto f = status();
    f[i]++;
    feed(e, f, t += 100);
    assert(!e.status_recent() && e.power() == -1);
  }

  tick(e, 10001);
  const auto sent = e.tx_count();
  tick(e, 10002);
  assert(e.tx_count() == sent + 6 && !e.status_recent());  // retry grace
  auto pair = HELLO;
  auto f = status();
  pair.insert(pair.end(), f.begin(), f.end());
  feed(e, pair, 10100);
  assert(e.status_recent() && e.power() == 1);
  e.set_auto_keepalive(false);
  e.set_tx(false);
  feed(e, HELLO, 19000);
  tick(e, 20162);
  assert(e.status_recent());
  tick(e, 20163);
  assert(!e.status_recent() && e.power() == 1);

  f[12] = 0;  // standby, with variant mode/speed and arbitrary checksum
  f[13] = 1;
  f[14] = 4;
  feed(e, f, UINT32_MAX - 63);
  assert(e.status_recent() && e.power() == 0 && e.mode() == 1 && e.fan() == 4);
  tick(e, 9998);
  assert(e.status_recent());
  tick(e, 9999);
  assert(!e.status_recent());
  tick(e, 0);  // a further full wrap must not resurrect stale data
  assert(!e.status_recent());
}
