#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>

namespace esphome::uart {
constexpr int UART_CONFIG_PARITY_NONE = 0;
struct UARTDevice {
  std::deque<uint8_t> input;
  void check_uart_settings(int, int, int, int) {}
  bool available() const { return !input.empty(); }
  bool read_byte(uint8_t *b) {
    *b = input.front();
    input.pop_front();
    return true;
  }
  void write_array(const uint8_t *, size_t) {}
#ifdef LEGACY_UART
  void flush() {}
#else
  enum class Result { SUCCESS };
  Result flush() { return Result::SUCCESS; }
#endif
};
}  // namespace esphome::uart
