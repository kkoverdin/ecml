#pragma once

#include <cerrno>
#include <cstring>
#include <span>
#include <vector>

#include "ecml/ecml_rawsocket.hpp"
#include "servo_acceptance_device.hpp"

namespace ecml::test {

class VirtualServoTransport {
public:
  explicit VirtualServoTransport(VirtualServo &servo) : servo_{servo} {}

  ecml::network::SendResult send(std::span<const std::byte> tx) {
    tx_.resize(tx.size());
    std::memcpy(tx_.data(), tx.data(), tx.size());

    rx_ = servo_.exchange(tx_);
    rx_consumed_ = false;
    return {ecml::network::SendResult::Status::Success, tx.size()};
  }

  ecml::network::ReceiveResult receive(std::span<std::byte> dst) {
    if (rx_consumed_) {
      return {ecml::network::ReceiveResult::Status::SystemError, 0, 0, ENODATA};
    }
    rx_consumed_ = true;
    if (rx_.empty()) {
      return {ecml::network::ReceiveResult::Status::SystemError, 0, 0, ENODATA};
    }
    if (rx_.size() > dst.size()) {
      return {ecml::network::ReceiveResult::Status::Truncated, dst.size(),
              rx_.size(), 0};
    }
    std::memcpy(dst.data(), rx_.data(), rx_.size());
    return {ecml::network::ReceiveResult::Status::Success, rx_.size(),
            rx_.size(), 0};
  }

private:
  VirtualServo &servo_;
  std::vector<std::uint8_t> tx_;
  std::vector<std::uint8_t> rx_;
  bool rx_consumed_{false};
};

} // namespace ecml::test
