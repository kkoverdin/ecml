#include "ecml/ecml_ethernet.hpp"
#include "servo_acceptance_device.hpp"
#include "servo_acceptance_master.hpp"

#include "ecml/ecml_frame.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

namespace ecml::test {

namespace {

using namespace ecml::protocol;

constexpr std::uint16_t al_control = 0x0120;
constexpr std::uint16_t al_status = 0x0130;
constexpr std::uint16_t fmmu_base = 0x0600;
constexpr std::uint16_t sm_mbx_out = 0x0800;
constexpr std::uint16_t sm_mbx_in = 0x0808;
constexpr std::uint16_t sm_out = 0x0810;
constexpr std::uint16_t sm_in = 0x0818;
constexpr std::uint16_t pdo_out = 0x1000;
constexpr std::uint16_t pdo_in = 0x1100;
constexpr std::uint16_t mbx_out = 0x1200;
constexpr std::uint16_t mbx_in = 0x1280;
constexpr std::uint16_t sync_activation = 0x0981;
constexpr std::uint16_t sync_cycle = 0x09A0;

constexpr std::uint16_t pre_op = 0x02;
constexpr std::uint16_t safe_op = 0x04;
constexpr std::uint16_t op = 0x08;

constexpr std::uint32_t fmmu_out_logical = 0x18000000;
constexpr std::uint32_t fmmu_in_logical = 0x18000002;
constexpr std::uint16_t expected_wkc = 3;
constexpr std::size_t mailbox_size = 128;
constexpr std::size_t sdo_message_size = 16;

std::uint16_t rd16(std::span<const std::uint8_t> b, std::size_t off) {
  return static_cast<std::uint16_t>(b[off] |
                                    (static_cast<unsigned>(b[off + 1]) << 8));
}
void wr16(std::span<std::uint8_t> b, std::size_t off, std::uint16_t v) {
  b[off] = static_cast<std::uint8_t>(v);
  b[off + 1] = static_cast<std::uint8_t>(v >> 8);
}
void wr32(std::span<std::uint8_t> b, std::size_t off, std::uint32_t v) {
  wr16(b, off, static_cast<std::uint16_t>(v));
  wr16(b, off + 2, static_cast<std::uint16_t>(v >> 16));
}

std::uint32_t ap_address(std::uint16_t offset) {
  return static_cast<std::uint32_t>(offset) << 16;
}

MacAddress broadcast_mac() {
  MacAddress m;
  m.bytes.fill(std::byte{0xFF});
  return m;
}
MacAddress local_mac() {
  MacAddress m;
  m.bytes = {std::byte{0x02}, std::byte{0x63}, std::byte{0x65},
             std::byte{0x6D}, std::byte{0x00}, std::byte{0x01}};
  return m;
}

class EcmlServoMaster final : public ServoMaster {
public:
  explicit EcmlServoMaster(VirtualServo &servo) : servo_{servo} {}
  bool discover() override {
    if (!configure_sm(sm_mbx_out, mbx_out, mailbox_size)) {
      return false;
    }
    if (!configure_sm(sm_mbx_in, mbx_in, mailbox_size)) {
      return false;
    }
    if (!write_al_control(pre_op)) {
      return false;
    }
    return wait_for_state(pre_op);
  }
  bool readSdo(std::uint16_t index, std::uint8_t subindex,
               std::vector<std::uint8_t> &data) override {
    std::array<std::uint8_t, sdo_message_size> req{};
    wr16(req, 0, 14);
    req[5] = 0x03;
    req[7] = 0x20;
    req[8] = 0x40;
    wr16(req, 9, index);
    req[11] = subindex;
    if (!write_register(mbx_out, req)) {
      return false;
    }
    std::array<std::uint8_t, mailbox_size> reply{};
    if (!read_register(mbx_in, reply)) {
      return false;
    }
    const auto reply_len = rd16(reply, 0);
    if (reply_len < 10 || reply_len > mailbox_size - 6) {
      return false;
    }
    if (reply[7] != 0x30) {
      return false;
    }
    if (reply[8] == 0x80) {
      return false;
    }
    if ((reply[8] & 0xE0) != 0x40) {
      return false;
    }
    const size_t size = 4 - ((reply[8] >> 2) & 0x03);
    data.assign(reply.begin() + 12, reply.begin() + 12 + size);
    return true;
  }
  bool writeSdo(std::uint16_t index, std::uint8_t subindex,
                std::span<const std::uint8_t> payload) override {
    if (payload.size() != 4) {
      return false;
    }
    std::array<std::uint8_t, sdo_message_size> req{};
    wr16(req, 0, 14);
    req[5] = 0x03;
    req[7] = 0x20;
    req[8] = 0x23;
    wr16(req, 9, index);
    req[11] = subindex;
    std::copy(payload.begin(), payload.end(), req.begin() + 12);
    if (!write_register(mbx_out, req)) {
      return false;
    }
    std::array<std::uint8_t, mailbox_size> reply{};
    if (!read_register(mbx_in, reply)) {
      return false;
    }
    const auto reply_len = rd16(reply, 0);
    if (reply_len < 10 || reply_len > mailbox_size - 6) {
      return false;
    }
    if (reply[7] != 0x30) {
      return false;
    }
    return reply[8] == 0x60;
  }

  bool configurePdos() override {
    if (!configure_sm(sm_out, pdo_out, 2)) {
      return false;
    }
    if (!configure_sm(sm_in, pdo_in, 2)) {
      return false;
    }
    if (!configure_fmmu(0, fmmu_out_logical, pdo_out, 2)) {
      return false;
    }
    if (!configure_fmmu(1, fmmu_in_logical, pdo_in, 1)) {
      return false;
    }
    return true;
  }

  bool configureSync0(std::uint32_t cycle_ns) override {
    std::array<std::uint8_t, 4> cycle_buf{};
    wr32(cycle_buf, 0, cycle_ns);
    if (!write_register(sync_cycle, cycle_buf)) {
      return false;
    }
    std::array<std::uint8_t, 1> act{0x03};
    return write_register(sync_activation, act);
  }

  bool requestState(std::uint16_t state) override {
    if (!write_al_control(state)) {
      return false;
    }
    return wait_for_state(state);
  }

  bool writeOutputs(std::uint16_t output) override {
    outputs_ = output;
    return true;
  }

  bool sendProcessData() override {
    std::array<std::byte, 128> frame{};
    auto created =
        FrameBuilder::create(EthernetHeader{.ether_type = ethercat_ether_type,
                                            .dst = broadcast_mac(),
                                            .src = local_mac()},
                             frame);
    if (!created.ok()) {
      return false;
    }
    std::array<std::byte, 4> payload{};
    payload[0] = std::byte{static_cast<std::uint8_t>(outputs_ & 0xFF)};
    payload[1] = std::byte{static_cast<std::uint8_t>(outputs_ >> 8)};
    const DatagramHeader hdr{.cmd = CommandType::LRW,
                             .idx = next_idx_++,
                             .address = fmmu_out_logical};
    if (created.builder->addDatagram(hdr, payload, 0) !=
        FrameBuilderAddDatagramStatus::Success) {
      return false;
    }
    auto fin = created.builder->finalize();
    if (!fin.ok()) {
      return false;
    }
    std::vector<std::uint8_t> tx(fin.frame->size());
    std::memcpy(tx.data(), fin.frame->data(), fin.frame->size());
    rx_ = servo_.exchange(tx);
    return true;
  }

  ProcessResult receiveProcessData() override {
    if (rx_.empty()) {
      return {false, 0};
    }
    std::span<const std::byte> rx_view{
        reinterpret_cast<const std::byte *>(rx_.data()), rx_.size()};
    auto parsed = FrameParser::create(rx_view);
    if (!parsed.ok()) {
      return {false, 0};
    }
    auto dg = parsed.parser->nextDatagram();
    if (!dg.ok()) {
      return {false, 0};
    }
    const auto wkc = dg.datagram->wkc();
    const auto data = dg.datagram->data();
    if (data.size() >= 4) {
      const auto lo = std::to_integer<std::uint8_t>(data[2]);
      const auto hi = std::to_integer<std::uint8_t>(data[3]);
      inputs_ = static_cast<std::uint16_t>(lo | (hi << 8));
    }
    return {wkc >= expected_wkc, wkc};
  }

  std::uint16_t readInputs() const override { return inputs_; }

private:
  bool configure_sm(std::uint16_t sm_offset, std::uint16_t phys,
                    std::uint16_t length) {
    std::array<std::uint8_t, 8> sm{};
    wr16(sm, 0, phys);
    wr16(sm, 2, length);
    sm[6] = 0x01;
    return write_register(sm_offset, sm);
  }

  bool configure_fmmu(std::uint8_t index, std::uint32_t logical,
                      std::uint16_t physical, std::uint8_t type) {
    std::array<std::uint8_t, 16> fmmu{};
    wr32(fmmu, 0, logical);
    wr16(fmmu, 4, 2);
    fmmu[6] = 0x00;
    fmmu[7] = 0x07;
    wr16(fmmu, 8, physical);
    fmmu[10] = 0x00;
    fmmu[11] = type;
    fmmu[12] = 0x01;
    return write_register(static_cast<uint16_t>(fmmu_base + index * 16), fmmu);
  }

  bool write_al_control(std::uint16_t state) {
    std::array<std::uint8_t, 2> buf{};
    wr16(buf, 0, state);
    return write_register(al_control, buf);
  }

  bool wait_for_state(std::uint16_t expected) {
    std::array<std::uint8_t, 2> buf{};
    if (!read_register(al_status, buf)) {
      return false;
    }
    return (rd16(buf, 0) & 0x0F) == (expected & 0x0F);
  }

  bool write_register(std::uint16_t offset, std::span<std::uint8_t> data) {
    return do_transfer(CommandType::APWR, offset, data);
  }

  bool read_register(std::uint16_t offset, std::span<std::uint8_t> data) {
    return do_transfer(CommandType::APRD, offset, data);
  }

  bool do_transfer(CommandType cmd, std::uint16_t offset,
                   std::span<std::uint8_t> data) {
    std::array<std::byte, 256> frame{};
    auto created =
        FrameBuilder::create(EthernetHeader{.ether_type = ethercat_ether_type,
                                            .dst = broadcast_mac(),
                                            .src = local_mac()},
                             frame);
    if (!created.ok()) {
      return false;
    }
    const std::span<const std::byte> payload{
        reinterpret_cast<const std::byte *>(data.data()), data.size()};
    const DatagramHeader hdr{
        .cmd = cmd, .idx = next_idx_++, .address = ap_address(offset)};
    if (created.builder->addDatagram(hdr, payload, 0) !=
        FrameBuilderAddDatagramStatus::Success) {
      return false;
    }
    auto fin = created.builder->finalize();
    if (!fin.ok()) {
      return false;
    }
    std::vector<std::uint8_t> tx(fin.frame->size());
    std::memcpy(tx.data(), fin.frame->data(), fin.frame->size());

    auto rx = servo_.exchange(tx);
    if (rx.empty()) {
      return false;
    }
    std::span<const std::byte> rx_view{
        reinterpret_cast<const std::byte *>(rx.data()), rx.size()};
    auto parsed = FrameParser::create(rx_view);
    if (!parsed.ok()) {
      return false;
    }
    auto dg = parsed.parser->nextDatagram();
    if (!dg.ok()) {
      return false;
    }
    const auto dg_data = dg.datagram->data();
    if (dg_data.size() != data.size()) {
      return false;
    }
    if (cmd == CommandType::APRD) {
      std::memcpy(data.data(), dg_data.data(), data.size());
    }
    return dg.datagram->wkc() > 0;
  }

  VirtualServo &servo_;
  std::uint16_t outputs_{0};
  std::uint16_t inputs_{0};
  std::vector<std::uint8_t> rx_;
  std::uint8_t next_idx_{0};
};

} // namespace

std::unique_ptr<ServoMaster> makeServoMaster(VirtualServo &servo) {
  return std::make_unique<EcmlServoMaster>(servo);
}

} // namespace ecml::test
