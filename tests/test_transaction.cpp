#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <span>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "ecml/ecml_transaction.hpp"

namespace {

using ecml::master::DatagramRequest;
using ecml::protocol::CommandType;
using ecml::protocol::MacAddress;
using PollStatus = ecml::master::PollResult::Status;
using SendStatus = ecml::master::SendResult::Status;
using TransportReceiveResult = ecml::network::ReceiveResult;
using TransportSendResult = ecml::network::SendResult;
using WireFrame = std::array<std::byte, 60>;

constexpr MacAddress source_mac{{std::byte{0x02}, std::byte{0x12},
                                 std::byte{0x13}, std::byte{0x14},
                                 std::byte{0x15}, std::byte{0x16}}};
constexpr MacAddress destination_mac{{std::byte{0xFF}, std::byte{0xFF},
                                      std::byte{0xFF}, std::byte{0xFF},
                                      std::byte{0xFF}, std::byte{0xFF}}};

constexpr WireFrame wireFrame(std::initializer_list<std::uint8_t> body) {
  WireFrame frame{};
  auto out = std::ranges::copy(destination_mac.bytes, frame.begin()).out;
  out = std::ranges::copy(source_mac.bytes, out).out;
  *out++ = std::byte{0x88};
  *out++ = std::byte{0xA4};
  for (const auto value : body) {
    *out++ = std::byte{value};
  }
  return frame;
}

constexpr auto read_request = wireFrame({
    0x0E, 0x10,
    0x04, 0x00, 0x01, 0x10, 0x30, 0x01, 0x02, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
});
constexpr auto read_reply = wireFrame({
    0x0E, 0x10,
    0x04, 0x00, 0x01, 0x10, 0x30, 0x01, 0x02, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x01, 0x00,
});
constexpr auto batch_request = wireFrame({
    0x1C, 0x10,
    0x0C, 0x00, 0x40, 0x30, 0x20, 0x10, 0x02, 0x80, 0x00, 0x00,
    0xBA, 0xBE, 0x00, 0x00,
    0x04, 0x01, 0x01, 0x10, 0x30, 0x01, 0x02, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
});
constexpr auto batch_reply = wireFrame({
    0x1C, 0x10,
    0x0C, 0x00, 0x40, 0x30, 0x20, 0x10, 0x02, 0x80, 0x00, 0x00,
    0x12, 0x34, 0x03, 0x00,
    0x04, 0x01, 0x01, 0x10, 0x30, 0x01, 0x02, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x01, 0x00,
});

constexpr std::size_t ether_type_offset = 12;
constexpr std::size_t ethercat_length_offset = 14;
constexpr std::size_t first_datagram_index_offset = 17;
constexpr std::size_t first_datagram_adp_offset = 18;
constexpr std::size_t second_datagram_register_offset = 34;
constexpr std::size_t second_datagram_wkc_offset = 42;
constexpr std::array al_operational{std::byte{0x08}, std::byte{0x00}};

struct ScriptedWire {
  std::deque<TransportSendResult> send_results;
  std::deque<std::variant<TransportReceiveResult, WireFrame>> incoming;
  std::vector<std::vector<std::byte>> send_attempts;
  std::size_t receive_calls{};
};

struct ScriptedTransport {
  ScriptedWire &wire;

  TransportSendResult send(std::span<const std::byte> bytes) {
    wire.send_attempts.emplace_back(bytes.begin(), bytes.end());
    if (wire.send_results.empty()) {
      return {TransportSendResult::Status::Success, bytes.size()};
    }

    const auto result = wire.send_results.front();
    wire.send_results.pop_front();
    return result;
  }

  TransportReceiveResult receive(std::span<std::byte> destination) {
    ++wire.receive_calls;
    if (wire.incoming.empty()) {
      return {TransportReceiveResult::Status::WouldBlock};
    }

    const auto next = wire.incoming.front();
    wire.incoming.pop_front();
    if (const auto *result = std::get_if<TransportReceiveResult>(&next)) {
      return *result;
    }

    const auto &frame = std::get<WireFrame>(next);
    if (frame.size() > destination.size()) {
      return {TransportReceiveResult::Status::Truncated, 0, frame.size()};
    }
    std::ranges::copy(frame, destination.begin());
    return {TransportReceiveResult::Status::Success, frame.size(), frame.size()};
  }
};

using Manager = ecml::master::TransactionManager<ScriptedTransport>;
constexpr auto no_timeout = Manager::Deadline::max();
constexpr auto already_expired = Manager::Deadline::min();

class OfflineTransactionTest : public ::testing::Test {
protected:
  ScriptedWire wire_;
  Manager manager_{ScriptedTransport{wire_}, source_mac, destination_mac};
  std::array<std::byte, 2> read_buffer_{};
  std::array<std::byte, 2> process_buffer_{std::byte{0xBA}, std::byte{0xBE}};

  DatagramRequest fixedRead() {
    return {CommandType::FPRD, read_buffer_, 0x01301001, 1};
  }

  std::array<DatagramRequest, 2> readBatch() {
    return {{{CommandType::LRW, process_buffer_, 0x10203040, 3}, fixedRead()}};
  }
};

TEST_F(OfflineTransactionTest, SendsFixedAddressReadAndCopiesReply) {
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
  EXPECT_EQ(wire_.receive_calls, 0U);
  const std::array requests{fixedRead()};
  wire_.incoming.emplace_back(read_reply);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  ASSERT_EQ(wire_.send_attempts.size(), 1U);
  EXPECT_TRUE(std::ranges::equal(wire_.send_attempts.front(), read_request));
  EXPECT_EQ(manager_.poll().status, PollStatus::Success);
  EXPECT_EQ(read_buffer_, al_operational);
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
}

TEST_F(OfflineTransactionTest, ExchangesChainedDatagramsInOrder) {
  const auto requests = readBatch();
  wire_.incoming.emplace_back(batch_reply);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  ASSERT_EQ(wire_.send_attempts.size(), 1U);
  EXPECT_TRUE(std::ranges::equal(wire_.send_attempts.front(), batch_request));
  EXPECT_EQ(manager_.poll().status, PollStatus::Success);
  constexpr std::array returned_process_data{std::byte{0x12}, std::byte{0x34}};
  EXPECT_EQ(process_buffer_, returned_process_data);
  EXPECT_EQ(read_buffer_, al_operational);
}

TEST_F(OfflineTransactionTest, RetriesNonblockingIoAndRejectsConcurrentSend) {
  const std::array requests{fixedRead()};
  wire_.send_results.push_back({TransportSendResult::Status::WouldBlock});
  wire_.send_results.push_back({TransportSendResult::Status::Interrupted});
  wire_.incoming.emplace_back(
      TransportReceiveResult{TransportReceiveResult::Status::Interrupted});
  wire_.incoming.emplace_back(
      TransportReceiveResult{TransportReceiveResult::Status::WouldBlock});
  wire_.incoming.emplace_back(read_reply);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  EXPECT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Busy);
  EXPECT_EQ(manager_.poll().status, PollStatus::Pending);
  EXPECT_EQ(manager_.poll().status, PollStatus::Pending);
  EXPECT_EQ(wire_.receive_calls, 0U);
  EXPECT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Busy);
  EXPECT_EQ(manager_.poll().status, PollStatus::Pending);
  EXPECT_EQ(manager_.poll().status, PollStatus::Pending);
  EXPECT_EQ(manager_.poll().status, PollStatus::Success);
  EXPECT_EQ(wire_.receive_calls, 3U);
  ASSERT_EQ(wire_.send_attempts.size(), 3U);
  for (const auto &attempt : wire_.send_attempts) {
    EXPECT_TRUE(std::ranges::equal(attempt, read_request));
  }
  EXPECT_EQ(read_buffer_, al_operational);
}

TEST_F(OfflineTransactionTest, PendingSendTimesOutWithoutRetrying) {
  const std::array requests{fixedRead()};
  wire_.send_results.push_back({TransportSendResult::Status::WouldBlock});

  ASSERT_EQ(manager_.send(requests, already_expired).status,
            SendStatus::Success);
  EXPECT_EQ(manager_.poll().status, PollStatus::Timeout);
  EXPECT_EQ(wire_.send_attempts.size(), 1U);
  EXPECT_EQ(wire_.receive_calls, 0U);
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
}

TEST_F(OfflineTransactionTest, PendingReceiveTimesOutWithoutConsumingAReply) {
  const std::array requests{fixedRead()};
  wire_.incoming.emplace_back(read_reply);

  ASSERT_EQ(manager_.send(requests, already_expired).status,
            SendStatus::Success);
  EXPECT_EQ(manager_.poll().status, PollStatus::Timeout);
  EXPECT_EQ(wire_.receive_calls, 0U);
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
}

TEST_F(OfflineTransactionTest, ReportsImmediateTransportSendFailure) {
  const std::array requests{fixedRead()};
  wire_.send_results.push_back(
      {TransportSendResult::Status::SystemError, 0, EIO});

  const auto result = manager_.send(requests, no_timeout);
  EXPECT_EQ(result.status, SendStatus::SendError);
  EXPECT_EQ(result.system_errno, EIO);
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);

  wire_.incoming.emplace_back(read_reply);
  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  EXPECT_EQ(manager_.poll().status, PollStatus::Success);
}

TEST_F(OfflineTransactionTest, ReportsTransportFailureDuringSendRetry) {
  const std::array requests{fixedRead()};
  wire_.send_results.push_back({TransportSendResult::Status::WouldBlock});
  wire_.send_results.push_back(
      {TransportSendResult::Status::SystemError, 0, EIO});

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  const auto result = manager_.poll();
  EXPECT_EQ(result.status, PollStatus::SendError);
  EXPECT_EQ(result.system_errno, EIO);
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
}

TEST_F(OfflineTransactionTest, ReportsTransportReceiveFailures) {
  const std::array requests{fixedRead()};
  const std::array faults{
      TransportReceiveResult{TransportReceiveResult::Status::SystemError, 0,
                             0, EIO},
      TransportReceiveResult{TransportReceiveResult::Status::Truncated, 0,
                             1600},
  };
  for (const auto fault : faults) {
    wire_.incoming.emplace_back(fault);
    ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
    const auto result = manager_.poll();
    EXPECT_EQ(result.status, PollStatus::ReceiveError);
    EXPECT_EQ(result.system_errno, fault.system_errno);
    EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
  }
  constexpr std::array<std::byte, 2> untouched{};
  EXPECT_EQ(read_buffer_, untouched);
}

TEST_F(OfflineTransactionTest, IgnoresNonEthercatTrafficAndPreviousReply) {
  const std::array requests{fixedRead()};
  wire_.incoming.emplace_back(read_reply);
  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  ASSERT_EQ(manager_.poll().status, PollStatus::Success);
  read_buffer_.fill(std::byte{0});

  auto arp = read_reply;
  arp[ether_type_offset] = std::byte{0x08};
  arp[ether_type_offset + 1] = std::byte{0x06};
  auto current_reply = read_reply;
  current_reply[first_datagram_index_offset] = std::byte{0x01};
  wire_.incoming.emplace_back(arp);
  wire_.incoming.emplace_back(read_reply);
  wire_.incoming.emplace_back(current_reply);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  EXPECT_EQ(manager_.poll().status, PollStatus::Pending);
  EXPECT_EQ(manager_.poll().status, PollStatus::Pending);
  constexpr std::array<std::byte, 2> untouched{};
  EXPECT_EQ(read_buffer_, untouched);
  EXPECT_EQ(manager_.poll().status, PollStatus::Success);
  EXPECT_EQ(read_buffer_, al_operational);
}

TEST_F(OfflineTransactionTest, RejectsReplyWithTruncatedEthercatPayload) {
  const std::array requests{fixedRead()};
  auto corrupted = read_reply;
  corrupted[ethercat_length_offset] = std::byte{0x7F};
  wire_.incoming.emplace_back(corrupted);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  EXPECT_EQ(manager_.poll().status, PollStatus::CorruptedFrame);
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
}

TEST_F(OfflineTransactionTest, RejectsWrongRegisterInSecondDatagram) {
  const auto requests = readBatch();
  auto wrong_register = batch_reply;
  wrong_register[second_datagram_register_offset] = std::byte{0x31};
  wire_.incoming.emplace_back(wrong_register);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  const auto result = manager_.poll();
  EXPECT_EQ(result.status, PollStatus::ResponseMismatch);
  EXPECT_EQ(result.failed_index, 1U);
}

TEST_F(OfflineTransactionTest, RejectsReplyFromADifferentFixedStation) {
  const std::array requests{fixedRead()};
  auto wrong_station = read_reply;
  wrong_station[first_datagram_adp_offset] = std::byte{0x02};
  wire_.incoming.emplace_back(wrong_station);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  EXPECT_EQ(manager_.poll().status, PollStatus::ResponseMismatch);
  constexpr std::array<std::byte, 2> untouched{};
  EXPECT_EQ(read_buffer_, untouched);
}

TEST_F(OfflineTransactionTest, WorkingCounterFailureLeavesAllBuffersUnchanged) {
  const auto requests = readBatch();
  const auto original_process_data = process_buffer_;
  const auto original_read_data = read_buffer_;
  auto wrong_wkc = batch_reply;
  wrong_wkc[second_datagram_wkc_offset] = std::byte{0x00};
  wire_.incoming.emplace_back(wrong_wkc);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  const auto result = manager_.poll();
  EXPECT_EQ(result.status, PollStatus::WkcMismatch);
  EXPECT_EQ(result.actual_wkc, 0U);
  EXPECT_EQ(result.failed_index, 1U);
  EXPECT_EQ(process_buffer_, original_process_data);
  EXPECT_EQ(read_buffer_, original_read_data);
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
}

TEST_F(OfflineTransactionTest, AcceptsAdpChangeInAutoIncrementReply) {
  const std::array requests{
      DatagramRequest{CommandType::APRD, read_buffer_, 0x0130FFFF, 1}};
  // Two slaves advance ADP from 0xFFFF to 0x0001. The second slave answers.
  constexpr auto reply = wireFrame({
      0x0E, 0x10,
      0x01, 0x00, 0x01, 0x00, 0x30, 0x01, 0x02, 0x00, 0x00, 0x00,
      0x04, 0x00, 0x01, 0x00,
  });
  wire_.incoming.emplace_back(reply);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  ASSERT_EQ(manager_.poll().status, PollStatus::Success);
  constexpr std::array al_safe_operational{std::byte{0x04}, std::byte{0x00}};
  EXPECT_EQ(read_buffer_, al_safe_operational);
}

TEST_F(OfflineTransactionTest, AcceptsAdpChangeInBroadcastReply) {
  const std::array requests{
      DatagramRequest{CommandType::BRD, read_buffer_, 0x01300000, 2}};
  constexpr auto reply = wireFrame({
      0x0E, 0x10,
      0x07, 0x00, 0x02, 0x00, 0x30, 0x01, 0x02, 0x00, 0x00, 0x00,
      0x0C, 0x00, 0x02, 0x00,
  });
  wire_.incoming.emplace_back(reply);

  ASSERT_EQ(manager_.send(requests, no_timeout).status, SendStatus::Success);
  ASSERT_EQ(manager_.poll().status, PollStatus::Success);
  constexpr std::array combined_al_status{std::byte{0x0C}, std::byte{0x00}};
  EXPECT_EQ(read_buffer_, combined_al_status);
}

TEST_F(OfflineTransactionTest, RejectsAnOversizedBatchWithoutSendingAPrefix) {
  std::array<std::byte, 1486> full_frame_payload{};
  const std::array requests{
      DatagramRequest{CommandType::LRW, full_frame_payload, 0x10203040, 3},
      fixedRead(),
  };

  const auto result = manager_.send(requests, no_timeout);
  EXPECT_EQ(result.status, SendStatus::FrameOverflow);
  EXPECT_EQ(result.failed_index, 1U);
  EXPECT_TRUE(wire_.send_attempts.empty());
  EXPECT_EQ(manager_.poll().status, PollStatus::Idle);
}

} // namespace
