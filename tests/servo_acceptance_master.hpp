#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ecml::test {

class VirtualServo;

struct ProcessResult {
  bool ok;
  std::uint16_t wkc;
};

class ServoMaster {
public:
  virtual ~ServoMaster() = default;

  virtual bool discover() = 0;
  virtual bool readSdo(std::uint16_t index, std::uint8_t subindex,
                       std::vector<std::uint8_t> &data) = 0;
  virtual bool writeSdo(std::uint16_t index, std::uint8_t subindex,
                        std::span<const std::uint8_t> data) = 0;
  virtual bool configurePdos() = 0;
  virtual bool configureSync0(std::uint32_t cycle_ns) = 0;
  virtual bool requestState(std::uint16_t state) = 0;
  virtual bool writeOutputs(std::uint16_t output) = 0;
  virtual bool sendProcessData() = 0;
  virtual ProcessResult receiveProcessData() = 0;
  virtual std::uint16_t readInputs() const = 0;
};

[[nodiscard]] std::unique_ptr<ServoMaster> makeServoMaster(VirtualServo &servo);

} // namespace ecml::test
