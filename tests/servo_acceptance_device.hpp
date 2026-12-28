#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ecml::test {

class VirtualServo {
public:
  VirtualServo();

  [[nodiscard]] std::vector<std::uint8_t>
  exchange(std::span<const std::uint8_t> frame);

  [[nodiscard]] std::uint16_t state() const;
  [[nodiscard]] std::uint32_t sync0Cycle() const;
  [[nodiscard]] bool sync0Active() const;
  [[nodiscard]] std::uint32_t objectValue() const;

  bool drop_process_reply{};
  std::uint16_t process_wkc{3};
  bool reject_op{};
  std::uint16_t input_word{0x5678};
  std::uint16_t last_output{};
  unsigned process_frames{};
  unsigned sdo_aborts{};

private:
  void setAlState(std::uint16_t request);
  void respondToMailbox(std::span<const std::uint8_t> request);
  void writeRegisters(std::uint16_t address,
                      std::span<const std::uint8_t> data);
  [[nodiscard]] std::optional<std::uint32_t>
  pdoAddress(std::uint16_t sm, std::uint16_t physical, std::uint8_t type) const;
  [[nodiscard]] std::uint16_t transferPdos(std::uint32_t address,
                                           std::span<std::uint8_t> data);
  [[nodiscard]] std::uint16_t handleDatagram(std::uint8_t command,
                                             std::uint16_t adp,
                                             std::uint16_t ado,
                                             std::span<std::uint8_t> data);

  std::array<std::uint8_t, 65536> registers_{};
  std::array<std::uint8_t, 8192> eeprom_{};
  std::uint32_t object_value_{0x12345678};
  std::uint64_t clock_ns_{5000000};
};

} // namespace ecml::test
