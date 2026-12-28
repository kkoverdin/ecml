#include <array>
#include <chrono>
#include <cstdint>
#include <gtest/gtest.h>
#include <optional>
#include <vector>

#include "ecml/ecml_master.hpp"
#include "servo_acceptance_device.hpp"
#include "virtual_servo_transport.hpp"

namespace {

using ecml::CyclicResult;
using ecml::Master;
using ecml::MasterConfig;
using ecml::TransferResult;
using ecml::test::VirtualServo;
using ecml::test::VirtualServoTransport;

using MasterT = Master<VirtualServoTransport>;
using Clock = MasterT::Clock;
using Deadline = MasterT::Deadline;

constexpr uint16_t al_control = 0x0120;
constexpr uint16_t al_status = 0x0130;
constexpr uint16_t sm_mbx_out = 0x0800;
constexpr uint16_t sm_mbx_in = 0x0808;
constexpr uint16_t sm_out = 0x0810;
constexpr uint16_t sm_in = 0x0818;
constexpr uint16_t fmmu_base = 0x0600;
constexpr uint16_t pdo_out = 0x1000;
constexpr uint16_t pdo_in = 0x1100;
constexpr uint16_t mbx_out = 0x1200;
constexpr uint16_t mbx_in = 0x1280;
constexpr uint32_t fmmu_out_logical = 0x18000000;
constexpr uint32_t fmmu_in_logical = 0x18000002;
constexpr uint16_t expected_wkc = 3;

constexpr uint16_t pre_op = 0x02;
constexpr uint16_t safe_op = 0x04;
constexpr uint16_t op = 0x08;

constexpr unsigned as_u8(std::byte b) {
  return static_cast<unsigned>(std::to_integer<uint8_t>(b));
}

ecml::protocol::MacAddress broadcast_mac() {
  ecml::protocol::MacAddress m;
  m.bytes.fill(std::byte{0xFF});
  return m;
}
ecml::protocol::MacAddress local_mac() {
  ecml::protocol::MacAddress m;
  m.bytes = {std::byte{0x02}, std::byte{0x63}, std::byte{0x65},
             std::byte{0x6D}, std::byte{0x00}, std::byte{0x01}};
  return m;
}
ecml::protocol::MacAddress multicast_mac() {
  ecml::protocol::MacAddress m;
  m.bytes = {std::byte{0x01}, std::byte{0x00}, std::byte{0x5E},
             std::byte{0x00}, std::byte{0x00}, std::byte{0x01}};
  return m;
}

Deadline dl() { return Clock::now() + std::chrono::milliseconds{100}; }

std::array<std::byte, 8> make_sm_bytes(uint16_t phys, uint16_t len,
                                       uint8_t control) {
  std::array<std::byte, 8> sm{};
  sm[0] = std::byte{static_cast<uint8_t>(phys & 0xFF)};
  sm[1] = std::byte{static_cast<uint8_t>(phys >> 8)};
  sm[2] = std::byte{static_cast<uint8_t>(len & 0xFF)};
  sm[3] = std::byte{static_cast<uint8_t>(len >> 8)};
  sm[4] = std::byte{control};
  sm[6] = std::byte{0x01}; // enable
  return sm;
}

std::array<std::byte, 16> make_fmmu_bytes(uint32_t logical, uint16_t phys,
                                          uint16_t len, uint8_t type) {
  std::array<std::byte, 16> f{};
  f[0] = std::byte{static_cast<uint8_t>(logical & 0xFF)};
  f[1] = std::byte{static_cast<uint8_t>((logical >> 8) & 0xFF)};
  f[2] = std::byte{static_cast<uint8_t>((logical >> 16) & 0xFF)};
  f[3] = std::byte{static_cast<uint8_t>((logical >> 24) & 0xFF)};
  f[4] = std::byte{static_cast<uint8_t>(len & 0xFF)};
  f[5] = std::byte{static_cast<uint8_t>(len >> 8)};
  f[6] = std::byte{0x00};
  f[7] = std::byte{0x07};
  f[8] = std::byte{static_cast<uint8_t>(phys & 0xFF)};
  f[9] = std::byte{static_cast<uint8_t>(phys >> 8)};
  f[10] = std::byte{0x00};
  f[11] = std::byte{type};
  f[12] = std::byte{0x01};
  return f;
}

TEST(MasterCreate, BroadcastAsSourceRejected) {
  VirtualServo servo;
  auto r =
      MasterT::create(VirtualServoTransport{servo},
                      {.source = broadcast_mac(), .destination = local_mac()});
  EXPECT_FALSE(r.ok());
  EXPECT_EQ(r.status, MasterT::CreateResult::Status::InvalidSourceMac);
  EXPECT_FALSE(r.master.has_value());
}

TEST(MasterCreate, MulticastAsSourceRejected) {
  VirtualServo servo;
  auto r =
      MasterT::create(VirtualServoTransport{servo},
                      {.source = multicast_mac(), .destination = local_mac()});
  EXPECT_FALSE(r.ok());
  EXPECT_EQ(r.status, MasterT::CreateResult::Status::InvalidSourceMac);
}

TEST(MasterCreate, MulticastAsDestinationRejected) {
  VirtualServo servo;
  auto r =
      MasterT::create(VirtualServoTransport{servo},
                      {.source = local_mac(), .destination = multicast_mac()});
  EXPECT_FALSE(r.ok());
  EXPECT_EQ(r.status, MasterT::CreateResult::Status::InvalidDestinationMac);
}

TEST(MasterCreate, BroadcastDestinationAccepted) {
  VirtualServo servo;
  auto r =
      MasterT::create(VirtualServoTransport{servo},
                      {.source = local_mac(), .destination = broadcast_mac()});
  EXPECT_TRUE(r.ok());
  EXPECT_TRUE(r.master.has_value());
}

TEST(MasterCreate, UnicastDestinationAccepted) {
  VirtualServo servo;
  auto r = MasterT::create(VirtualServoTransport{servo},
                           {.source = local_mac(), .destination = local_mac()});
  EXPECT_TRUE(r.ok());
}

class MasterTest : public ::testing::Test {
protected:
  void SetUp() override {
    auto r = MasterT::create(
        VirtualServoTransport{servo_},
        {.source = local_mac(), .destination = broadcast_mac()});
    ASSERT_TRUE(r.ok());
    master_.emplace(std::move(*r.master));
  }

  VirtualServo servo_;
  std::optional<MasterT> master_;
};

TEST_F(MasterTest, WriteAlControlAndReadStatus) {
  std::array<std::byte, 2> ctrl{std::byte{pre_op}, std::byte{0x00}};
  auto wr = master_->writeRegister(al_control, ctrl, dl());
  ASSERT_TRUE(wr.ok());
  EXPECT_EQ(wr.actual_wkc, 1U);
  EXPECT_EQ(servo_.state() & 0x0F, pre_op);

  std::array<std::byte, 2> stat{};
  auto rd = master_->readRegister(al_status, stat, dl());
  ASSERT_TRUE(rd.ok());
  EXPECT_EQ(rd.actual_wkc, 1U);
  EXPECT_EQ(as_u8(stat[0]) & 0x0F, pre_op);
}

TEST_F(MasterTest, WriteRegisterStoresBytes) {
  std::array<std::byte, 4> data{std::byte{0xDE}, std::byte{0xAD},
                                std::byte{0xBE}, std::byte{0xEF}};
  ASSERT_TRUE(master_->writeRegister(0x0900, data, dl()).ok());

  std::array<std::byte, 4> back{};
  ASSERT_TRUE(master_->readRegister(0x0900, back, dl()).ok());
  EXPECT_EQ(as_u8(back[0]), 0xDEu);
  EXPECT_EQ(as_u8(back[1]), 0xADu);
  EXPECT_EQ(as_u8(back[2]), 0xBEu);
  EXPECT_EQ(as_u8(back[3]), 0xEFu);
}

TEST_F(MasterTest, EmptyDataRejected) {
  EXPECT_EQ(master_->readRegister(al_status, {}, dl()).status,
            TransferResult::Status::BadInput);
  EXPECT_EQ(master_->writeRegister(al_control, {}, dl()).status,
            TransferResult::Status::BadInput);
}

TEST_F(MasterTest, WriteRegisterRejectsOverflow) {
  std::array<std::byte, 32> buf{};
  EXPECT_EQ(master_->writeRegister(0xFFF0, buf, dl()).status,
            TransferResult::Status::BadInput);
}

TEST_F(MasterTest, WriteRegisterRejectsHugePayload) {
  std::vector<std::byte> huge(200);
  EXPECT_EQ(master_->writeRegister(0x0100, huge, dl()).status,
            TransferResult::Status::BadInput);
}

class MasterOpTest : public MasterTest {
protected:
  void SetUp() override {
    MasterTest::SetUp();
    auto &m = *master_;

    std::array<std::byte, 2> pre{std::byte{pre_op}, std::byte{0x00}};
    ASSERT_TRUE(m.writeRegister(al_control, pre, dl()).ok());
    ASSERT_EQ(servo_.state() & 0x0F, pre_op);

    auto sm2 = make_sm_bytes(pdo_out, 2, 0x24);
    auto sm3 = make_sm_bytes(pdo_in, 2, 0x20);
    ASSERT_TRUE(m.writeRegister(sm_out, sm2, dl()).ok());
    ASSERT_TRUE(m.writeRegister(sm_in, sm3, dl()).ok());

    auto f0 = make_fmmu_bytes(fmmu_out_logical, pdo_out, 2, 2);
    auto f1 = make_fmmu_bytes(fmmu_in_logical, pdo_in, 2, 1);
    ASSERT_TRUE(m.writeRegister(fmmu_base, f0, dl()).ok());
    ASSERT_TRUE(m.writeRegister(fmmu_base + 16, f1, dl()).ok());

    std::array<std::byte, 2> safe{std::byte{safe_op}, std::byte{0x00}};
    ASSERT_TRUE(m.writeRegister(al_control, safe, dl()).ok());
    ASSERT_EQ(servo_.state() & 0x0F, safe_op);

    std::array<std::byte, 2> op_state{std::byte{op}, std::byte{0x00}};
    ASSERT_TRUE(m.writeRegister(al_control, op_state, dl()).ok());
    ASSERT_EQ(servo_.state() & 0x0F, op);
  }
};

TEST_F(MasterOpTest, ExchangesInputsAndOutputs) {
  servo_.input_word = 0xABCD;
  const auto prev_cycles = servo_.process_frames;

  auto r =
      master_->cyclicExchange(0x1234, fmmu_out_logical, expected_wkc, dl());

  ASSERT_TRUE(r.ok()) << "status=" << static_cast<int>(r.status);
  EXPECT_EQ(r.actual_wkc, expected_wkc);
  EXPECT_EQ(r.inputs, 0xABCD);
  EXPECT_EQ(servo_.last_output, 0x1234);
  EXPECT_EQ(servo_.process_frames, prev_cycles + 1U);
}

TEST_F(MasterOpTest, ReportsWkcMismatch) {
  servo_.process_wkc = 2;
  const auto prev_cycles = servo_.process_frames;

  auto r =
      master_->cyclicExchange(0x1234, fmmu_out_logical, expected_wkc, dl());

  EXPECT_FALSE(r.ok());
  EXPECT_EQ(r.status, CyclicResult::Status::WkcMismatch);
  EXPECT_EQ(r.actual_wkc, 2U);
  EXPECT_EQ(r.inputs, 0U);
  EXPECT_EQ(servo_.process_frames, prev_cycles + 1U);
}

TEST_F(MasterOpTest, ReportsDroppedReply) {
  servo_.drop_process_reply = true;
  const auto prev_cycles = servo_.process_frames;

  auto r =
      master_->cyclicExchange(0x1234, fmmu_out_logical, expected_wkc, dl());

  EXPECT_FALSE(r.ok());
  EXPECT_EQ(r.status, CyclicResult::Status::ReceiveError);
  EXPECT_EQ(r.actual_wkc, 0U);
  EXPECT_EQ(r.inputs, 0U);
  EXPECT_EQ(servo_.process_frames, prev_cycles + 1U);
}

TEST_F(MasterOpTest, MultipleConsecutiveCycles) {
  for (uint16_t i = 0; i < 5; ++i) {
    servo_.input_word = static_cast<uint16_t>(0x1000 + i);
    const auto outputs = static_cast<uint16_t>(0x2000 + i);

    auto r =
        master_->cyclicExchange(outputs, fmmu_out_logical, expected_wkc, dl());

    ASSERT_TRUE(r.ok()) << "cycle " << i
                        << " status=" << static_cast<int>(r.status);
    EXPECT_EQ(r.inputs, 0x1000 + i);
    EXPECT_EQ(servo_.last_output, outputs);
  }
}

} // namespace
