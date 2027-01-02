#pragma once

#include "ecml/ecml_transaction.hpp"
#include <chrono>
#include <type_traits>

namespace ecml {

constexpr auto default_tm{std::chrono::milliseconds{100}};
constexpr uint8_t error_bit_mask = 0x10;
constexpr uint8_t byte_mask = 0xFF;
constexpr uint8_t al_state_mask = 0x0F;
constexpr uint8_t byte_shift = 8;
constexpr uint8_t init_mask = 0x01;
constexpr uint8_t pre_op_mask = 0x02;
constexpr uint8_t safe_op_mask = 0x04;
constexpr uint8_t op_mask = 0x08;
constexpr uint32_t sdo_obj_not_found = 0x06020000;
constexpr uint32_t sdo_access_denied = 0x06010000;
constexpr uint32_t sdo_subindex_not_found = 0x06090011;
constexpr uint32_t sdo_invalid_size = 0x06070010;
constexpr uint32_t sdo_read_only = 0x06010002;
constexpr uint16_t fmmu_base = 0x0600;
constexpr size_t address_space_size = 0x10000;
constexpr uint16_t al_status_code_reg = 0x0134;
constexpr uint16_t al_status_reg = 0x0130;
constexpr uint16_t al_control_reg = 0x0120;
constexpr uint16_t sync_activation = 0x0981;
constexpr uint16_t sync_cycle = 0x09A0;

struct MasterConfig {
  protocol::MacAddress source;
  protocol::MacAddress destination;
  uint16_t default_expected_wkc{1};
  std::chrono::nanoseconds default_timeout{default_tm};
};

struct TransferResult {
  enum class Status : uint8_t {
    Success,
    SendError,
    ReceiveError,
    Timeout,
    CorruptedFrame,
    ResponseMismatch,
    WkcMismatch,
    BadInput
  };
  Status status{Status::Success};
  uint16_t actual_wkc{};
  int system_errno{};
  std::chrono::nanoseconds roundtrip{};
  [[nodiscard]] bool ok() const { return status == Status::Success; }
};

struct AlStateResult {
  enum class Status : uint8_t {
    Success,               // transition succeeded, target reached
    WriteError,            // APWR AL Control
    ReadError,             // APRD AL Status
    Timeout,               // state didn't settle before deadline
    TransitionRejected,    // AL Status has Error bit see al_status_code
    InvalidRequestedState, // target not in {INIT, PREOP, SAFEOP, OP}
  };
  Status status{Status::Success};
  uint16_t actual_state{}; // low 4 bits of AL Status (INIT/PREOP/SAFEOP/OP)
  uint16_t al_status_full{};
  uint16_t al_status_code{}; // from 0x0134
  int system_errno{};
  std::chrono::nanoseconds roundtrip{};

  [[nodiscard]] bool ok() const noexcept { return status == Status::Success; }
  [[nodiscard]] bool errorBit() const noexcept {
    return (al_status_full & error_bit_mask) != 0;
  }
  [[nodiscard]] bool isInit() const noexcept {
    return (actual_state & al_state_mask) == init_mask;
  }
  [[nodiscard]] bool isPreOp() const noexcept {
    return (actual_state & al_state_mask) == pre_op_mask;
  }
  [[nodiscard]] bool isSafeOp() const noexcept {
    return (actual_state & al_state_mask) == safe_op_mask;
  }
  [[nodiscard]] bool isOp() const noexcept {
    return (actual_state & al_state_mask) == op_mask;
  }
};

struct SdoReadResult {
  enum class Status : uint8_t {
    Success,
    TransferError, // underlying APRD/APWR failed
    Timeout,       // mailbox didnt respond
    ProtocolError, // wrong mailbox type / wrong SDO command byte
    SdoAbort,      // slave returned abort
    SizeMismatch,  // expedited size not in [1..4]
  };
  Status status{Status::Success};
  // vector for simplicity doesnt affect efficiency since sdo is not RT
  std::vector<std::byte> data; // valid on Success empty otherwise
  uint32_t abort_code{};       // valid on SdoAbort
  int system_errno{};
  std::chrono::nanoseconds roundtrip{};

  [[nodiscard]] bool ok() const noexcept { return status == Status::Success; }
  // some Error codes see ETG.1000
  [[nodiscard]] bool isObjectNotFound() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_obj_not_found;
  }
  [[nodiscard]] bool isAccessDenied() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_access_denied;
  }
  [[nodiscard]] bool isSubindexNotFound() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_subindex_not_found;
  }
  [[nodiscard]] bool isInvalidSize() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_invalid_size;
  }
};

struct SdoWriteResult {
  enum class Status : uint8_t {
    Success,
    TransferError,
    Timeout,
    ProtocolError,
    SdoAbort,
  };
  Status status{Status::Success};
  uint32_t abort_code{};
  int system_errno{};
  std::chrono::nanoseconds roundtrip{};

  [[nodiscard]] bool ok() const noexcept { return status == Status::Success; }
  [[nodiscard]] bool isObjectNotFound() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_obj_not_found;
  }
  [[nodiscard]] bool isAccessDenied() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_access_denied;
  }
  [[nodiscard]] bool isSubindexNotFound() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_subindex_not_found;
  }
  [[nodiscard]] bool isInvalidSize() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_invalid_size;
  }
  [[nodiscard]] bool isReadOnly() const noexcept {
    return status == Status::SdoAbort && abort_code == sdo_read_only;
  }
};

struct CyclicResult {
  enum class Status : uint8_t {
    Success,
    SendError,
    Timeout,
    ReceiveError,
    CorruptedFrame,
    ResponseMismatch,
    WkcMismatch // actual_wkc != expected — slave(s) dropped
  };
  Status status{Status::Success};
  uint16_t actual_wkc{};
  uint16_t inputs{}; // read data from input PDO
  int system_errno{};
  std::chrono::nanoseconds roundtrip{};

  [[nodiscard]] bool ok() const noexcept { return status == Status::Success; }
};

inline TransferResult::Status
mapPollStatus(master::PollResult::Status status) noexcept {
  switch (status) {
  case master::PollResult::Status::Success:
    return TransferResult::Status::Success;
  case master::PollResult::Status::Timeout:
    return TransferResult::Status::Timeout;
  case master::PollResult::Status::SendError:
    return TransferResult::Status::SendError;
  case master::PollResult::Status::ReceiveError:
    return TransferResult::Status::ReceiveError;
  case master::PollResult::Status::CorruptedFrame:
    return TransferResult::Status::CorruptedFrame;
  case master::PollResult::Status::ResponseMismatch:
    return TransferResult::Status::ResponseMismatch;
  case master::PollResult::Status::WkcMismatch:
    return TransferResult::Status::WkcMismatch;
    // Idle, Pending
  default:
    return TransferResult::Status::SendError;
  }
}

inline CyclicResult::Status
mapPollStatusCyclic(master::PollResult::Status status) noexcept {
  switch (status) {
  case master::PollResult::Status::Success:
    return CyclicResult::Status::Success;
  case master::PollResult::Status::Timeout:
    return CyclicResult::Status::Timeout;
  case master::PollResult::Status::SendError:
    return CyclicResult::Status::SendError;
  case master::PollResult::Status::ReceiveError:
    return CyclicResult::Status::ReceiveError;
  case master::PollResult::Status::CorruptedFrame:
    return CyclicResult::Status::CorruptedFrame;
  case master::PollResult::Status::ResponseMismatch:
    return CyclicResult::Status::ResponseMismatch;
  case master::PollResult::Status::WkcMismatch:
    return CyclicResult::Status::WkcMismatch;
  default:
    return CyclicResult::Status::SendError;
  }
}

template <network::PacketTransport Transport> class Master {
public:
  struct CreateResult {
    enum class Status : uint8_t {
      Success,
      InvalidSourceMac,
      InvalidDestinationMac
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
                                           const MasterConfig &cfg) noexcept;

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
                                           uint16_t len, uint8_t control,
                                           Deadline deadline) noexcept;
  [[nodiscard]] TransferResult configureFmmu(uint8_t idx, uint32_t logical,
                                             uint16_t phys, uint16_t length,
                                             uint8_t type,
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
                                            uint16_t expected_wkc,
                                            Deadline deadline) noexcept;

private:
  Master(Transport transport, const MasterConfig &cfg) noexcept;
  master::TransactionManager<Transport> txn_;
  MasterConfig config_;
};

template <network::PacketTransport Transport>
TransferResult Master<Transport>::transfer(protocol::CommandType cmd,
                                           uint32_t address,
                                           std::span<std::byte> data,
                                           Deadline deadline) noexcept {
  master::DatagramRequest req{.command = cmd,
                              .buffer = data,
                              .address = address,
                              .expected_wkc = config_.default_expected_wkc};
  auto send_res = txn_.send(std::span{&req, 1}, deadline);
  if (!send_res.ok()) {
    return {.status = TransferResult::Status::SendError,
            .actual_wkc = 0,
            .system_errno = send_res.system_errno,
            .roundtrip = {}};
  }
  for (;;) {
    auto poll = txn_.poll();
    if (poll.status == master::PollResult::Status::Pending) {
      continue;
    }
    return {.status = mapPollStatus(poll.status),
            .actual_wkc = poll.actual_wkc,
            .system_errno = poll.system_errno,
            .roundtrip = poll.roundtrip_time};
  }
}

template <network::PacketTransport Transport>
CyclicResult Master<Transport>::cyclicExchange(uint16_t outputs,
                                               uint32_t logical_address,
                                               uint16_t expected_wkc,
                                               Deadline deadline) noexcept {
  std::array<std::byte, 4> payload{};
  payload[0] = static_cast<std::byte>(outputs & byte_mask);
  payload[1] = static_cast<std::byte>((outputs >> byte_shift) & byte_mask);
  master::DatagramRequest req{.command = protocol::CommandType::LRW,
                              .buffer = std::span<std::byte>{payload},
                              .address = logical_address,
                              .expected_wkc = expected_wkc};
  auto send_res = txn_.send(std::span{&req, 1}, deadline);
  if (!send_res.ok()) {
    return {.status = CyclicResult::Status::SendError,
            .actual_wkc = 0,
            .inputs = 0,
            .system_errno = send_res.system_errno,
            .roundtrip = {}};
  }
  master::PollResult poll;
  for (;;) {
    poll = txn_.poll();
    if (poll.status != master::PollResult::Status::Pending) {
      break;
    }
  }
  if (poll.status != master::PollResult::Status::Success) {
    return {.status = mapPollStatusCyclic(poll.status),
            .actual_wkc = poll.actual_wkc,
            .inputs = 0,
            .system_errno = poll.system_errno,
            .roundtrip = poll.roundtrip_time};
  }
  const auto inputs =
      static_cast<uint16_t>(static_cast<uint16_t>(payload[2]) |
                            (static_cast<uint16_t>(payload[3]) << byte_shift));
  return {.status = CyclicResult::Status::Success,
          .actual_wkc = poll.actual_wkc,
          .inputs = inputs,
          .system_errno = 0,
          .roundtrip = poll.roundtrip_time};
}

template <network::PacketTransport Transport>
Master<Transport>::Master(Transport transport, const MasterConfig &cfg) noexcept
    : txn_{std::move(transport), cfg.source, cfg.destination}, config_{cfg} {}

template <network::PacketTransport Transport>
Master<Transport>::CreateResult
Master<Transport>::create(Transport transport,
                          const MasterConfig &cfg) noexcept {
  const auto src_first = std::to_integer<uint8_t>(cfg.source.bytes[0]);
  // source must be unicast
  if ((src_first & 0x01) != 0) {
    return {CreateResult::Status::InvalidSourceMac, std::nullopt};
  }
  const auto dst_first = std::to_integer<uint8_t>(cfg.destination.bytes[0]);
  const bool dst_is_multicast = (dst_first & 0x01) != 0;
  bool dst_is_broadcast = true;
  for (auto byte : cfg.destination.bytes) {
    if (byte != std::byte{byte_mask}) {
      dst_is_broadcast = false;
      break;
    }
  }
  if (dst_is_multicast && !dst_is_broadcast) {
    return {CreateResult::Status::InvalidDestinationMac, std::nullopt};
  }
  return {CreateResult::Status::Success, Master{std::move(transport), cfg}};
}

template <network::PacketTransport Transport>
TransferResult Master<Transport>::readRegister(uint16_t offset,
                                               std::span<std::byte> data,
                                               Deadline deadline) noexcept {
  if (data.empty()) {
    return {.status = TransferResult::Status::BadInput};
  }
  if (static_cast<size_t>(offset) + data.size() > address_space_size) {
    return {.status = TransferResult::Status::BadInput};
  }
  return transfer(protocol::CommandType::APRD,
                  static_cast<uint32_t>(offset) << 2 * byte_shift, data,
                  deadline);
}

template <network::PacketTransport Transport>
TransferResult Master<Transport>::writeRegister(uint16_t offset,
                                                std::span<const std::byte> data,
                                                Deadline deadline) noexcept {
  if (data.empty()) {
    return {.status = TransferResult::Status::BadInput};
  }
  if (static_cast<size_t>(offset) + data.size() > address_space_size) {
    return {.status = TransferResult::Status::BadInput};
  }
  std::array<std::byte, 64> local{};
  if (data.size() > local.size()) {
    return {.status = TransferResult::Status::BadInput};
  }
  std::ranges::copy(data, local.begin());
  return transfer(protocol::CommandType::APWR,
                  static_cast<uint32_t>(offset) << 2 * byte_shift,
                  std::span<std::byte>{local.data(), data.size()}, deadline);
  ;
}

template <network::PacketTransport Transport>
TransferResult Master<Transport>::configureSm(uint16_t sm_offset, uint16_t phys,
                                              uint16_t len, uint8_t control,
                                              Deadline deadline) noexcept {
  std::array<std::byte, 8> sm{};
  sm[0] = std::byte{static_cast<uint8_t>(phys & byte_mask)};
  sm[1] = std::byte{static_cast<uint8_t>((phys >> byte_shift) & byte_mask)};
  sm[2] = std::byte{static_cast<uint8_t>(len & byte_mask)};
  sm[3] = std::byte{static_cast<uint8_t>((len >> byte_shift) & byte_mask)};
  sm[4] = std::byte{control};
  sm[6] = std::byte{0x01}; // enable
  return writeRegister(sm_offset, sm, deadline);
}

template <network::PacketTransport Transport>
TransferResult Master<Transport>::configureFmmu(uint8_t idx, uint32_t logical,
                                                uint16_t phys, uint16_t length,
                                                uint8_t type,
                                                Deadline deadline) noexcept {
  if (length == 0) {
    return {.status = TransferResult::Status::BadInput};
  }
  std::array<std::byte, 16> fmmu{};
  fmmu[0] = std::byte{static_cast<uint8_t>(logical & byte_mask)};
  fmmu[1] =
      std::byte{static_cast<uint8_t>((logical >> byte_shift) & byte_mask)};
  fmmu[2] = std::byte{
      static_cast<uint8_t>((logical >> (2 * byte_shift)) & byte_mask)};
  fmmu[3] = std::byte{
      static_cast<uint8_t>((logical >> (3 * byte_shift)) & byte_mask)};
  fmmu[4] = std::byte{static_cast<uint8_t>(length & byte_mask)};
  fmmu[5] = std::byte{static_cast<uint8_t>((length >> byte_shift) & byte_mask)};
  fmmu[6] = std::byte{0x00}; // logical start
  fmmu[7] = std::byte{0x07}; // logical end
  fmmu[8] = std::byte{static_cast<uint8_t>(phys & byte_mask)};
  fmmu[9] = std::byte{static_cast<uint8_t>((phys >> byte_shift) & byte_mask)};
  fmmu[10] = std::byte{0x00}; // physical start
  fmmu[11] = std::byte{type};
  fmmu[12] = std::byte{0x01};
  return writeRegister(static_cast<uint16_t>(fmmu_base + (idx * 16)), fmmu,
                       deadline);
}

template <network::PacketTransport Transport>
AlStateResult Master<Transport>::readAlStatus(Deadline deadline) noexcept {
  std::array<std::byte, 2> status_buf{};
  auto status = readRegister(al_status_reg, status_buf, deadline);
  if (!status.ok()) {
    return {.status = AlStateResult::Status::ReadError,
            .system_errno = status.system_errno,
            .roundtrip = status.roundtrip};
  }
  std::array<std::byte, 2> code_buf{};
  auto code = readRegister(al_status_code_reg, code_buf, deadline);
  if (!code.ok()) {
    return {.status = AlStateResult::Status::ReadError,
            .system_errno = code.system_errno,
            .roundtrip = status.roundtrip + code.roundtrip};
  }
  const auto full = static_cast<uint16_t>(
      std::to_integer<uint8_t>(status_buf[0]) |
      (static_cast<uint16_t>(std::to_integer<uint8_t>(status_buf[1]))
       << byte_shift));
  const auto code_val = static_cast<uint16_t>(
      std::to_integer<uint8_t>(code_buf[0]) |
      (static_cast<uint16_t>(std::to_integer<uint8_t>(code_buf[1]))
       << byte_shift));
  return {.status = AlStateResult::Status::Success,
          .actual_state = static_cast<uint16_t>(full & al_state_mask),
          .al_status_full = full,
          .al_status_code = code_val,
          .roundtrip = status.roundtrip + code.roundtrip};
}

template <network::PacketTransport Transport>
AlStateResult Master<Transport>::requestState(uint16_t target,
                                              Deadline deadline) noexcept {
  const auto low = static_cast<uint16_t>(target & al_state_mask);
  if (low != init_mask && low != pre_op_mask && low != safe_op_mask &&
      low != op_mask) {
    return {.status = AlStateResult::Status::InvalidRequestedState};
  }
  std::array<std::byte, 2> ctrl_buf{};
  ctrl_buf[0] = std::byte{static_cast<uint8_t>(target & byte_mask)};
  ctrl_buf[1] =
      std::byte{static_cast<uint8_t>((target >> byte_shift) & byte_mask)};
  auto write = writeRegister(al_control_reg, ctrl_buf, deadline);
  if (!write.ok()) {
    return {.status = AlStateResult::Status::WriteError,
            .system_errno = write.system_errno,
            .roundtrip = write.roundtrip};
  }
  auto status = readAlStatus(deadline);
  if (!status.ok()) {
    return status; // ReadError
  }
  status.roundtrip += write.roundtrip;
  if (status.errorBit()) {
    status.status = AlStateResult::Status::TransitionRejected;
    return status;
  }
  if ((status.actual_state & al_state_mask) != low) {
    status.status = AlStateResult::Status::Timeout;
    return status;
  }
  status.status = AlStateResult::Status::Success;
  return status;
}

template <network::PacketTransport Transport>
TransferResult Master<Transport>::configureSync0(uint32_t cycle_ns,
                                                 Deadline deadline) noexcept {
  std::array<std::byte, 4> cycle_buf{};
  cycle_buf[0] = std::byte{static_cast<uint8_t>(cycle_ns & byte_mask)};
  cycle_buf[1] =
      std::byte{static_cast<uint8_t>((cycle_ns >> byte_shift) & byte_mask)};
  cycle_buf[2] = std::byte{
      static_cast<uint8_t>((cycle_ns >> (2 * byte_shift)) & byte_mask)};
  cycle_buf[3] = std::byte{
      static_cast<uint8_t>((cycle_ns >> (3 * byte_shift)) & byte_mask)};
  auto write = writeRegister(sync_cycle, cycle_buf, deadline);
  if (!write.ok()) {
    return write;
  }
  std::array<std::byte, 1> act{std::byte{0x03}};
  return writeRegister(sync_activation, act, deadline);
}

} // namespace ecml
