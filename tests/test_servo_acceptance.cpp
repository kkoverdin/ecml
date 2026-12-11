#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include "servo_acceptance_device.hpp"
#include "servo_acceptance_master.hpp"

namespace {

using ecml::test::makeServoMaster;
using ecml::test::ServoMaster;
using ecml::test::VirtualServo;

constexpr std::uint16_t initial_state = 0x01;
constexpr std::uint16_t pre_op = 0x02;
constexpr std::uint16_t safe_op = 0x04;
constexpr std::uint16_t operational = 0x08;
constexpr std::uint16_t al_error = 0x10;
constexpr std::uint16_t expected_wkc = 3;
constexpr std::uint32_t cycle_ns = 1'000'000;

class ServoAcceptance : public ::testing::Test {
protected:
  void SetUp() override {
    master_ = makeServoMaster(servo_);
    ASSERT_TRUE(master_)
        << "Connect ECML's master through makeServoMaster(VirtualServo&) "
           "to run the servo acceptance tests.";
  }

  void discover() {
    ASSERT_EQ(servo_.state(), initial_state);
    ASSERT_TRUE(master_->discover()) << "EtherCAT discovery failed";
    ASSERT_EQ(servo_.state(), pre_op)
        << "Discovery must leave the drive in PRE-OP";
  }

  void configureForSafeOp() {
    ASSERT_TRUE(master_->configurePdos()) << "PDO mapping failed";
    ASSERT_TRUE(master_->configureSync0(cycle_ns)) << "DC/SYNC0 setup failed";
    ASSERT_EQ(servo_.sync0Cycle(), cycle_ns) << "Unexpected SYNC0 cycle in ESC";
    ASSERT_TRUE(servo_.sync0Active()) << "SYNC0 was not activated in the ESC";
    ASSERT_TRUE(master_->requestState(safe_op)) << "SAFE-OP request failed";
    ASSERT_EQ(servo_.state(), safe_op);
  }

  void enterOp() {
    ASSERT_TRUE(master_->requestState(operational)) << "OP request failed";
    ASSERT_EQ(servo_.state(), operational);
  }

  void startDrive() {
    ASSERT_NO_FATAL_FAILURE(discover());
    ASSERT_NO_FATAL_FAILURE(configureForSafeOp());
    ASSERT_NO_FATAL_FAILURE(enterOp());
  }

  void expectProcessCycle(std::uint16_t output, std::uint16_t input) {
    servo_.input_word = input;
    const auto previous_cycles = servo_.process_frames;
    ASSERT_TRUE(master_->writeOutputs(output));
    ASSERT_TRUE(master_->sendProcessData());
    const auto response = master_->receiveProcessData();
    ASSERT_TRUE(response.ok);
    EXPECT_EQ(response.wkc, expected_wkc);
    EXPECT_EQ(servo_.process_frames, previous_cycles + 1U);
    EXPECT_EQ(servo_.last_output, output);
    EXPECT_EQ(master_->readInputs(), input);
  }

  VirtualServo servo_;
  std::unique_ptr<ServoMaster> master_;
};

TEST_F(ServoAcceptance, StartsDriveAndExchangesProcessData) {
  ASSERT_NO_FATAL_FAILURE(discover());

  constexpr std::uint16_t object_index = 0x2000;
  constexpr std::uint8_t subindex = 0;
  const std::vector<std::uint8_t> initial{0x78, 0x56, 0x34, 0x12};
  constexpr std::array<std::uint8_t, 4> written{0x11, 0x22, 0x33, 0x44};
  const std::vector<std::uint8_t> expected_after_write(written.begin(),
                                                       written.end());
  std::vector<std::uint8_t> value;
  ASSERT_TRUE(master_->readSdo(object_index, subindex, value));
  EXPECT_EQ(value, initial);
  ASSERT_TRUE(master_->writeSdo(object_index, subindex, written));
  EXPECT_EQ(servo_.objectValue(), 0x44332211U);
  ASSERT_TRUE(master_->readSdo(object_index, subindex, value));
  EXPECT_EQ(value, expected_after_write);

  const auto previous_aborts = servo_.sdo_aborts;
  EXPECT_FALSE(master_->readSdo(0xFFFF, subindex, value)) << "SDO abort expected";
  EXPECT_EQ(servo_.sdo_aborts, previous_aborts + 1U);
  EXPECT_EQ(value, expected_after_write);
  ASSERT_TRUE(master_->readSdo(object_index, subindex, value));
  EXPECT_EQ(value, expected_after_write);

  ASSERT_NO_FATAL_FAILURE(configureForSafeOp());
  ASSERT_NO_FATAL_FAILURE(enterOp());
  ASSERT_NO_FATAL_FAILURE(expectProcessCycle(0x1234, 0x5678));
  ASSERT_NO_FATAL_FAILURE(expectProcessCycle(0x89AB, 0xCDEF));
}

TEST_F(ServoAcceptance, ReportsDriveRejectionOfOp) {
  ASSERT_NO_FATAL_FAILURE(discover());
  ASSERT_NO_FATAL_FAILURE(configureForSafeOp());
  servo_.reject_op = true;

  EXPECT_FALSE(master_->requestState(operational));
  EXPECT_EQ(servo_.state(), safe_op | al_error);
}

TEST_F(ServoAcceptance, RejectsReducedWorkingCounterAndRecovers) {
  ASSERT_NO_FATAL_FAILURE(startDrive());
  servo_.process_wkc = 2;

  const auto previous_cycles = servo_.process_frames;
  ASSERT_TRUE(master_->writeOutputs(0x1234));
  ASSERT_TRUE(master_->sendProcessData());
  const auto response = master_->receiveProcessData();
  EXPECT_FALSE(response.ok);
  EXPECT_EQ(response.wkc, 2U);
  EXPECT_EQ(servo_.process_frames, previous_cycles + 1U);

  servo_.process_wkc = expected_wkc;
  ASSERT_NO_FATAL_FAILURE(expectProcessCycle(0x89AB, 0xCDEF));
}

TEST_F(ServoAcceptance, ReportsDroppedResponseAndRecovers) {
  ASSERT_NO_FATAL_FAILURE(startDrive());
  ASSERT_NO_FATAL_FAILURE(expectProcessCycle(0x1234, 0x5678));

  servo_.drop_process_reply = true;
  servo_.input_word = 0xDEAD;
  const auto previous_cycles = servo_.process_frames;
  ASSERT_TRUE(master_->writeOutputs(0x4321));
  ASSERT_TRUE(master_->sendProcessData());
  const auto response = master_->receiveProcessData();
  EXPECT_FALSE(response.ok);
  EXPECT_EQ(response.wkc, 0U);
  EXPECT_EQ(servo_.process_frames, previous_cycles + 1U);
  EXPECT_EQ(master_->readInputs(), 0x5678U);

  servo_.drop_process_reply = false;
  ASSERT_NO_FATAL_FAILURE(expectProcessCycle(0x89AB, 0xCDEF));
}

} // namespace
