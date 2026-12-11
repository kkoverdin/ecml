#include "ecml/ecml_frame.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <span>

namespace {

using ecml::protocol::CommandType;
using ecml::protocol::DatagramHeader;
using ecml::protocol::EthernetHeader;
using ecml::protocol::FrameBuilder;
using ecml::protocol::FrameBuilderAddDatagramStatus;
using ecml::protocol::FrameParser;

template <typename... Octets> constexpr auto bytes(Octets... octets) {
  return std::array{static_cast<std::byte>(octets)...};
}

constexpr EthernetHeader ethernet{
    .dst = {bytes(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF)},
    .src = {bytes(0x02, 0x63, 0x65, 0x6D, 0x00, 0x01)},
};

constexpr auto delta_reply = bytes(
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x63, 0x65, 0x6D, 0x00, 0x01,
    0x88, 0xA4, 0x49, 0x10,
    // NOP
    0x00, 0x31, 0x00, 0x00, 0x00, 0x09, 0x04, 0x80, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // ARMW, DC system time 0x12345678
    0x0D, 0x32, 0x01, 0x00, 0x10, 0x09, 0x04, 0x80, 0x00, 0x00,
    0x78, 0x56, 0x34, 0x12, 0x01, 0x00,
    // LRD, mailbox status
    0x0A, 0x33, 0x00, 0x00, 0x00, 0x09, 0x01, 0x80, 0x00, 0x00,
    0x08, 0x01, 0x00,
    // LRW, PDO input and WKC 3 for one slave with inputs and outputs
    0x0C, 0x34, 0x00, 0x00, 0x00, 0x00, 0x02, 0x80, 0x00, 0x00,
    0xA5, 0x5A, 0x03, 0x00,
    // BRD, AL status OP
    0x07, 0x35, 0x01, 0x00, 0x30, 0x01, 0x02, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x01, 0x00);

struct DatagramFixture {
  DatagramHeader header;
  std::span<const std::byte> payload;
  std::uint16_t wkc;
};

constexpr auto nop_data = bytes(0, 0, 0, 0);
constexpr auto dc_time = bytes(0x78, 0x56, 0x34, 0x12);
constexpr auto mailbox_status = bytes(0x08);
constexpr auto pdo_input = bytes(0xA5, 0x5A);
constexpr auto al_status = bytes(0x08, 0x00);

constexpr std::array<DatagramFixture, 5> delta_datagrams{{
    {{.cmd = CommandType::NOP, .idx = 0x31, .address = 0x09000000}, nop_data, 0},
    {{.cmd = CommandType::ARMW, .idx = 0x32, .address = 0x09100001}, dc_time, 1},
    {{.cmd = CommandType::LRD, .idx = 0x33, .address = 0x09000000},
     mailbox_status, 1},
    {{.cmd = CommandType::LRW, .idx = 0x34}, pdo_input, 3},
    {{.cmd = CommandType::BRD, .idx = 0x35, .address = 0x01300001}, al_status, 1},
}};

} // namespace

TEST(EthercatWireCompatibility, EncodesCemDeltaReply) {
  std::array<std::byte, 128> buffer{};
  auto created = FrameBuilder::create(ethernet, buffer);
  ASSERT_TRUE(created.ok());

  for (const auto &expected : delta_datagrams) {
    SCOPED_TRACE(expected.header.idx);
    ASSERT_EQ(created.builder->addDatagram(expected.header, expected.payload,
                                           expected.wkc),
              FrameBuilderAddDatagramStatus::Success);
  }

  const auto finalized = created.builder->finalize();
  ASSERT_TRUE(finalized.ok());
  EXPECT_TRUE(std::ranges::equal(*finalized.frame, delta_reply));
}

TEST(EthercatWireCompatibility, DecodesCemDeltaReply) {
  auto created = FrameParser::create(delta_reply);
  ASSERT_TRUE(created.ok());
  auto &parser = *created.parser;

  EXPECT_EQ(parser.ethernetHeader().dst, ethernet.dst);
  EXPECT_EQ(parser.ethernetHeader().src, ethernet.src);
  EXPECT_EQ(parser.ethernetHeader().ether_type, 0x88A4);
  EXPECT_EQ(parser.ethercatHeader().length, 73);

  for (std::size_t i = 0; i < delta_datagrams.size(); ++i) {
    const auto &expected = delta_datagrams[i];
    SCOPED_TRACE(i);
    const auto parsed = parser.nextDatagram();
    ASSERT_TRUE(parsed.datagram.has_value());
    const auto &datagram = *parsed.datagram;
    EXPECT_EQ(datagram.header().cmd, expected.header.cmd);
    EXPECT_EQ(datagram.header().idx, expected.header.idx);
    EXPECT_EQ(datagram.header().address, expected.header.address);
    EXPECT_EQ(datagram.header().len, expected.payload.size());
    EXPECT_EQ(datagram.header().more_datagrams, i + 1 < delta_datagrams.size());
    EXPECT_EQ(datagram.wkc(), expected.wkc);
    EXPECT_TRUE(std::ranges::equal(datagram.data(), expected.payload));
  }
  EXPECT_TRUE(parser.nextDatagram().done());
}

TEST(EthercatWireCompatibility, PadsShortFrameAndIgnoresIncomingPadding) {
  constexpr auto brd = bytes(
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x63, 0x65, 0x6D, 0x00, 0x01,
      0x88, 0xA4, 0x0E, 0x10, 0x07, 0x35, 0x01, 0x00, 0x30, 0x01, 0x02, 0x00,
      0x00, 0x00, 0x08, 0x00, 0x01, 0x00);
  std::array<std::byte, 60> buffer;
  buffer.fill(std::byte{0xA5});

  auto created = FrameBuilder::create(ethernet, buffer);
  ASSERT_TRUE(created.ok());
  const auto &status = delta_datagrams.back();
  ASSERT_EQ(created.builder->addDatagram(status.header, status.payload,
                                         status.wkc),
            FrameBuilderAddDatagramStatus::Success);
  const auto finalized = created.builder->finalize();
  ASSERT_TRUE(finalized.ok());
  const auto tx = *finalized.frame;
  ASSERT_EQ(tx.size(), 60);
  EXPECT_TRUE(std::ranges::equal(tx.first(brd.size()), brd));
  EXPECT_TRUE(std::ranges::all_of(tx.subspan(brd.size()), [](std::byte octet) {
    return octet == std::byte{0};
  }));

  std::ranges::fill(std::span(buffer).subspan(brd.size()), std::byte{0xA5});
  auto rx = FrameParser::create(buffer);
  ASSERT_TRUE(rx.ok());
  const auto parsed = rx.parser->nextDatagram();
  ASSERT_TRUE(parsed.datagram.has_value());
  EXPECT_EQ(parsed.datagram->wkc(), 1);
  EXPECT_TRUE(std::ranges::equal(parsed.datagram->data(), al_status));
  EXPECT_TRUE(rx.parser->nextDatagram().done());
}

TEST(EthercatWireCompatibility, AcceptsExactlyTheStandardEthernetMtu) {
  constexpr std::size_t max_frame_size = 1514;
  constexpr std::size_t max_datagram_data = 1486;
  constexpr auto prefix = bytes(
      0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02, 0x63, 0x65, 0x6D, 0x00, 0x01,
      0x88, 0xA4, 0xDA, 0x15, 0x0C, 0xFE, 0x78, 0x56, 0x34, 0x12, 0xCE, 0x05,
      0x00, 0x00);
  constexpr auto counter = bytes(0x23, 0x01);
  constexpr DatagramHeader header{
      .cmd = CommandType::LRW, .idx = 0xFE, .address = 0x12345678};
  std::array<std::byte, max_datagram_data + 1> data{};
  data.front() = std::byte{0xC3};
  data[max_datagram_data - 1] = std::byte{0x7E};
  const auto payload = std::span(data).first(max_datagram_data);
  std::array<std::byte, max_frame_size + 1> buffer{};

  auto created = FrameBuilder::create(ethernet, buffer);
  ASSERT_TRUE(created.ok());
  EXPECT_NE(created.builder->addDatagram(header, data),
            FrameBuilderAddDatagramStatus::Success);
  ASSERT_EQ(created.builder->addDatagram(header, payload, 0x0123),
            FrameBuilderAddDatagramStatus::Success);
  EXPECT_NE(created.builder->addDatagram(header, {}),
            FrameBuilderAddDatagramStatus::Success);

  const auto finalized = created.builder->finalize();
  ASSERT_TRUE(finalized.ok());
  const auto tx = *finalized.frame;
  ASSERT_EQ(tx.size(), max_frame_size);
  EXPECT_TRUE(std::ranges::equal(tx.first(prefix.size()), prefix));
  EXPECT_TRUE(
      std::ranges::equal(tx.subspan(prefix.size(), payload.size()), payload));
  EXPECT_TRUE(std::ranges::equal(tx.last(counter.size()), counter));

  auto rx = FrameParser::create(tx);
  ASSERT_TRUE(rx.ok());
  const auto parsed = rx.parser->nextDatagram();
  ASSERT_TRUE(parsed.datagram.has_value());
  EXPECT_EQ(parsed.datagram->wkc(), 0x0123);
  EXPECT_TRUE(std::ranges::equal(parsed.datagram->data(), payload));
  EXPECT_TRUE(rx.parser->nextDatagram().done());
}
