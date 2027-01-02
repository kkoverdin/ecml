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
  EXPECT_EQ(as_u8(back[0]), 0xDEU);
  EXPECT_EQ(as_u8(back[1]), 0xADU);
  EXPECT_EQ(as_u8(back[2]), 0xBEU);
  EXPECT_EQ(as_u8(back[3]), 0xEFU);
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

    ASSERT_TRUE(m.requestState(pre_op, dl()).ok());
    ASSERT_TRUE(m.configureSm(sm_out, pdo_out, 2, 0x24, dl()).ok());
    ASSERT_TRUE(m.configureSm(sm_in, pdo_in, 2, 0x20, dl()).ok());
    ASSERT_TRUE(m.configureFmmu(0, fmmu_out_logical, pdo_out, 2, 2, dl()).ok());
    ASSERT_TRUE(m.configureFmmu(1, fmmu_in_logical, pdo_in, 2, 1, dl()).ok());
    ASSERT_TRUE(m.requestState(safe_op, dl()).ok());
    ASSERT_TRUE(m.requestState(op, dl()).ok());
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

TEST_F(MasterTest, ConfigureSmStoresAllFields) {
  auto r = master_->configureSm(sm_mbx_out, mbx_out, 128, 0x26, dl());
  ASSERT_TRUE(r.ok());
  std::array<std::byte, 8> buf{};
  ASSERT_TRUE(master_->readRegister(sm_mbx_out, buf, dl()).ok());
  EXPECT_EQ(as_u8(buf[0]), 0x00U);
  EXPECT_EQ(as_u8(buf[1]), 0x12U);
  EXPECT_EQ(as_u8(buf[2]), 0x80U);
  EXPECT_EQ(as_u8(buf[3]), 0x00U);
  EXPECT_EQ(as_u8(buf[4]), 0x26U);
  EXPECT_EQ(as_u8(buf[5]), 0x00U);
  EXPECT_EQ(as_u8(buf[6]), 0x01U);
}

TEST_F(MasterTest, ConfigureSmWithDefferentControls) {
  ASSERT_TRUE(master_->configureSm(sm_mbx_out, mbx_out, 128, 0x26, dl()).ok());
  ASSERT_TRUE(master_->configureSm(sm_mbx_in, mbx_in, 128, 0x22, dl()).ok());
  std::array<std::byte, 8> b0{};
  std::array<std::byte, 8> b1{};
  ASSERT_TRUE(master_->readRegister(sm_mbx_out, b0, dl()).ok());
  ASSERT_TRUE(master_->readRegister(sm_mbx_in, b1, dl()).ok());
  EXPECT_EQ(as_u8(b0[4]), 0x26U);
  EXPECT_EQ(as_u8(b1[4]), 0x22U);
}

TEST_F(MasterTest, ConfigureFmmuStoresAllFields) {
  auto r = master_->configureFmmu(0, fmmu_out_logical, pdo_out, 2, 2, dl());
  ASSERT_TRUE(r.ok());
  std::array<std::byte, 16> buf{};
  ASSERT_TRUE(master_->readRegister(fmmu_base, buf, dl()).ok());
  EXPECT_EQ(as_u8(buf[0]), 0x00U);
  EXPECT_EQ(as_u8(buf[1]), 0x00U);
  EXPECT_EQ(as_u8(buf[2]), 0x00U);
  EXPECT_EQ(as_u8(buf[3]), 0x18U);
  EXPECT_EQ(as_u8(buf[4]), 0x02U);
  EXPECT_EQ(as_u8(buf[5]), 0x00U);
  EXPECT_EQ(as_u8(buf[6]), 0x00U);
  EXPECT_EQ(as_u8(buf[7]), 0x07U);
  EXPECT_EQ(as_u8(buf[8]), 0x00U);
  EXPECT_EQ(as_u8(buf[9]), 0x10U);
  EXPECT_EQ(as_u8(buf[10]), 0x00U);
  EXPECT_EQ(as_u8(buf[11]), 0x02U);
  EXPECT_EQ(as_u8(buf[12]), 0x01U);
}

TEST_F(MasterTest, ConfigureFmmuStoresCustomLength) {
  ASSERT_TRUE(master_->configureFmmu(0, 0x10000000, 0x1000, 4, 2, dl()).ok());
  std::array<std::byte, 16> buf{};
  ASSERT_TRUE(master_->readRegister(fmmu_base, buf, dl()).ok());
  EXPECT_EQ(as_u8(buf[4]), 0x04U);
  EXPECT_EQ(as_u8(buf[5]), 0x00U);
}

TEST_F(MasterTest, ConfigureFmmuRejectsZeroLength) {
  auto r = master_->configureFmmu(0, fmmu_out_logical, pdo_out, 0, 2, dl());
  EXPECT_FALSE(r.ok());
  EXPECT_EQ(r.status, TransferResult::Status::BadInput);
}

TEST_F(MasterTest, RequestStatePreOpSucceeds) {
  auto request = master_->requestState(pre_op, dl());
  ASSERT_TRUE(request.ok()) << "status=" << static_cast<int>(request.status);
  EXPECT_EQ(request.actual_state, pre_op);
  EXPECT_TRUE(request.isPreOp());
  EXPECT_FALSE(request.errorBit());
  EXPECT_EQ(servo_.state() & 0x0F, pre_op);
}

TEST_F(MasterTest, RequestStateRejectsInvalidTarget) {
  auto request = master_->requestState(0x03, dl());
  EXPECT_FALSE(request.ok());
  EXPECT_EQ(request.status, ecml::AlStateResult::Status::InvalidRequestedState);
  EXPECT_EQ(servo_.state() & 0x0F, 0x01);
}

TEST_F(MasterTest, RequestStateToOpRejectedWithoutPdo) {
  ASSERT_TRUE(master_->requestState(pre_op, dl()).ok());
  auto request = master_->requestState(op, dl());
  EXPECT_FALSE(request.ok());
  EXPECT_EQ(request.status, ecml::AlStateResult::Status::TransitionRejected);
  EXPECT_TRUE(request.errorBit());
  EXPECT_NE(request.al_status_code, 0U);
  EXPECT_EQ(servo_.state() & 0x0F, pre_op);
}

TEST_F(MasterTest, RequestStateOpRejectedByDrive) {
  auto &master = *master_;
  ASSERT_TRUE(master.requestState(pre_op, dl()).ok());
  ASSERT_TRUE(master.configureSm(sm_out, pdo_out, 2, 0x24, dl()).ok());
  ASSERT_TRUE(master.configureSm(sm_in, pdo_in, 2, 0x20, dl()).ok());
  ASSERT_TRUE(
      master.configureFmmu(0, fmmu_out_logical, pdo_out, 2, 2, dl()).ok());
  ASSERT_TRUE(
      master.configureFmmu(1, fmmu_in_logical, pdo_in, 2, 1, dl()).ok());
  ASSERT_TRUE(master.requestState(safe_op, dl()).ok());
  servo_.reject_op = true;
  auto request = master.requestState(op, dl());
  EXPECT_FALSE(request.ok());
  EXPECT_EQ(request.status, ecml::AlStateResult::Status::TransitionRejected);
}

TEST_F(MasterTest, ReadAlStatusReportsCurrentState) {
  ASSERT_TRUE(master_->requestState(pre_op, dl()).ok());
  auto request = master_->readAlStatus(dl());
  ASSERT_TRUE(request.ok());
  EXPECT_TRUE(request.isPreOp());
  EXPECT_FALSE(request.errorBit());
}

TEST_F(MasterTest, ConfigureSyncStoresCycleAndActivates) {
  auto request = master_->configureSync0(1'000'000, dl());
  ASSERT_TRUE(request.ok());
  EXPECT_EQ(servo_.sync0Cycle(), 1'000'000U);
  EXPECT_TRUE(servo_.sync0Active());
}

} // namespace
