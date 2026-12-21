#pragma once

#include "ecml/ecml_transaction.hpp"
#include <chrono>
#include <type_traits>

namespace ecml {

constexpr auto default_tm{std::chrono::milliseconds{100}};

struct MasterConfig {
  protocol::MacAddress source;
  protocol::MacAddress destination;
  uint16_t default_expected_wkc{1};
  std::chrono::nanoseconds default_timeout{default_tm};
};

struct TransferResult {};

struct AlStateResult {};

struct SdoReadResult {};

struct SdoWriteResult {};

struct CyclicResult {};

template <network::PacketTransport Transport> class Master {
public:
  struct CreateResult {
    enum class Status : uint8_t {
      Success,
      InvalidSourceMac,
      InvalidDestinationMac,
      TransportNotOpen
    };
    Status status{Status::Success};
    std::optional<Master> master;
    [[nodiscard]] bool ok() const noexcept { return status == Status::Success; }
  };

  using Clock = std::chrono::steady_clock;
  using Deadline = Clock::time_point;

  Master() = delete;

  ~Master() = default;

  Master(const Master &other) = delete;
  Master &operator=(const Master &other) = delete;

  Master(Master &&other) noexcept(std::is_nothrow_move_constructible_v<
                                  master::TransactionManager<Transport>>) =
      default;
  Master &operator=(Master &&other) noexcept(
      std::is_nothrow_move_assignable_v<
          master::TransactionManager<Transport>>) = default;

  [[nodiscard]] static CreateResult create(Transport transport,
                                           const MasterConfig &cfg);

  // for now only single datagram variant
  [[nodiscard]] TransferResult transfer(protocol::CommandType cmd,
                                        uint32_t address,
                                        std::span<std::byte> data,
                                        Deadline deadline) noexcept;
  [[nodiscard]] TransferResult readRegister(uint16_t offset,
                                            std::span<std::byte> data,
                                            Deadline deadline) noexcept;
  [[nodiscard]] TransferResult writeRegister(uint16_t offset,
                                             std::span<const std::byte> data,
                                             Deadline deadline) noexcept;
  [[nodiscard]] TransferResult configureSm(uint16_t sm_offset, uint16_t phys,
                                           uint16_t len,
                                           Deadline deadline) noexcept;
  [[nodiscard]] TransferResult configureFmmu(uint8_t idx, uint32_t logical,
                                             uint16_t phys, uint8_t type,
                                             Deadline deadline) noexcept;

  [[nodiscard]] TransferResult configureSync0(uint32_t cycle_ns,
                                              Deadline deadline) noexcept;

  [[nodiscard]] AlStateResult requestState(uint16_t target,
                                           Deadline deadline) noexcept;
  [[nodiscard]] AlStateResult readAlStatus(Deadline deadline) noexcept;

  [[nodiscard]] SdoReadResult readSdo(uint16_t index, uint8_t subindex,
                                      Deadline deadline) noexcept;
  [[nodiscard]] SdoWriteResult writeSdo(uint16_t index, uint8_t subindex,
                                        std::span<const std::byte> data,
                                        Deadline deadline) noexcept;

  [[nodiscard]] CyclicResult cyclicExchange(uint16_t outputs,
                                            uint32_t logical_address,
                                            uint16_t expected_ekc,
                                            Deadline deadline) noexcept;

private:
  Master(Transport transport, const MasterConfig &cfg) noexcept;
  master::TransactionManager<Transport> txn_;
  MasterConfig config_;
};

} // namespace ecml
