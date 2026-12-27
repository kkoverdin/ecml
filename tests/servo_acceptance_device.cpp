#include "servo_acceptance_device.hpp"

#include <algorithm>
#include <cstddef>

namespace {

constexpr std::size_t ethernet_header_size = 14;
constexpr std::size_t frame_header_size = 16;
constexpr std::size_t datagram_header_size = 10;
constexpr std::size_t datagram_overhead = 12;
constexpr std::size_t min_frame_size = 60;
constexpr std::size_t max_frame_size = 1514;
constexpr std::uint16_t size_mask = 0x07FF;
constexpr std::uint16_t next_datagram_bit = 0x8000;
constexpr std::uint16_t station_address_register = 0x0010;
constexpr std::uint16_t al_control = 0x0120;
constexpr std::uint16_t al_status = 0x0130;
constexpr std::uint16_t al_status_code = 0x0134;
constexpr std::uint16_t init = 0x01;
constexpr std::uint16_t pre_op = 0x02;
constexpr std::uint16_t safe_op = 0x04;
constexpr std::uint16_t operational = 0x08;
constexpr std::uint16_t al_error = 0x10;
constexpr std::uint16_t eeprom_control = 0x0502;
constexpr std::uint16_t eeprom_data = 0x0508;
constexpr std::uint16_t fmmu_base = 0x0600;
constexpr std::uint16_t output_sm = 0x0810;
constexpr std::uint16_t input_sm = 0x0818;
constexpr std::uint16_t mailbox_status = 0x080D;
constexpr std::uint8_t mailbox_full = 0x08;
constexpr std::uint16_t system_time = 0x0910;
constexpr std::uint16_t sync_activation = 0x0981;
constexpr std::uint16_t sync_cycle = 0x09A0;
constexpr std::uint16_t output_pdo = 0x1000;
constexpr std::uint16_t input_pdo = 0x1100;
constexpr std::uint16_t mailbox_out = 0x1200;
constexpr std::uint16_t mailbox_in = 0x1280;
constexpr std::uint16_t mailbox_size = 128;
constexpr std::uint16_t demo_object = 0x2000;

enum Command : std::uint8_t {
  aprd = 0x01,
  apwr = 0x02,
  aprw = 0x03,
  fprd = 0x04,
  fpwr = 0x05,
  brd = 0x07,
  bwr = 0x08,
  brw = 0x09,
  lrd = 0x0A,
  lrw = 0x0C,
  armw = 0x0D,
  frmw = 0x0E,
};

std::uint16_t read16(std::span<const std::uint8_t> data, std::size_t offset) {
  return static_cast<std::uint16_t>(
      data[offset] | (static_cast<unsigned>(data[offset + 1]) << 8));
}

std::uint32_t read32(std::span<const std::uint8_t> data, std::size_t offset) {
  return read16(data, offset) |
         (static_cast<std::uint32_t>(read16(data, offset + 2)) << 16);
}

void write16(std::span<std::uint8_t> data, std::size_t offset,
             std::uint16_t value) {
  data[offset] = static_cast<std::uint8_t>(value);
  data[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void write32(std::span<std::uint8_t> data, std::size_t offset,
             std::uint32_t value) {
  write16(data, offset, static_cast<std::uint16_t>(value));
  write16(data, offset + 2, static_cast<std::uint16_t>(value >> 16));
}

bool incrementsAdp(std::uint8_t command) {
  return command == aprd || command == apwr || command == aprw ||
         command == brd || command == bwr || command == brw || command == armw;
}

struct DatagramExtent {
  std::size_t offset;
  std::size_t length;
};

} // namespace

namespace ecml::test {

VirtualServo::VirtualServo() {
  write16(registers_, al_status, init);
  registers_[0x0004] = 4;              // FMMUs
  registers_[0x0005] = 8;              // SyncManagers
  registers_[0x0008] = 4;              // DC support
  write16(registers_, 0x0110, 0x0200); // Linked port 0
  write32(registers_, 0x0900, 1000);
  write32(registers_, system_time, static_cast<std::uint32_t>(clock_ns_));
  write32(registers_, 0x0918, static_cast<std::uint32_t>(clock_ns_));

  write32(eeprom_, 0x10, 0x01DD);
  write32(eeprom_, 0x14, 0x6010);
  write16(eeprom_, 0x30, mailbox_out);
  write16(eeprom_, 0x32, mailbox_size);
  write16(eeprom_, 0x34, mailbox_in);
  write16(eeprom_, 0x36, mailbox_size);
  write16(eeprom_, 0x38, 4);  // CoE
  write16(eeprom_, 0x80, 41); // SyncManager SII category
  write16(eeprom_, 0x82, 16); // Category length in words

  constexpr std::array addresses{mailbox_out, mailbox_in, output_pdo,
                                 input_pdo};
  constexpr std::array<std::uint8_t, 4> controls{0x26, 0x22, 0x24, 0x20};
  for (std::size_t sm = 0; sm < addresses.size(); ++sm) {
    const auto offset = 0x84 + 8 * sm;
    write16(eeprom_, offset, addresses[sm]);
    write16(eeprom_, offset + 2, sm < 2 ? mailbox_size : 2);
    eeprom_[offset + 4] = controls[sm];
    eeprom_[offset + 6] = 1;
    eeprom_[offset + 7] = static_cast<std::uint8_t>(sm + 1);
  }
  write16(eeprom_, 0xA4, 0xFFFF);
}

std::uint16_t VirtualServo::state() const {
  return read16(registers_, al_status);
}

std::uint32_t VirtualServo::sync0Cycle() const {
  return read32(registers_, sync_cycle);
}

bool VirtualServo::sync0Active() const {
  return (registers_[sync_activation] & 0x03) == 0x03;
}

std::uint32_t VirtualServo::objectValue() const { return object_value_; }

void VirtualServo::setAlState(std::uint16_t request) {
  const auto current = static_cast<std::uint16_t>(state() & 0x0F);
  const auto target = static_cast<std::uint16_t>(request & 0x0F);
  if ((state() & al_error) != 0 && (request & al_error) == 0 &&
      target != init) {
    return;
  }
  const bool pdo_configured =
      pdoAddress(output_sm, output_pdo, 2).has_value() &&
      pdoAddress(input_sm, input_pdo, 1).has_value();
  const bool can_transition =
      target == current || target == init || target == pre_op ||
      (target == safe_op && current >= pre_op && pdo_configured) ||
      (target == operational && current == safe_op && !reject_op);
  if (can_transition) {
    write16(registers_, al_status, target);
    write16(registers_, al_status_code, 0);
  } else {
    write16(registers_, al_status,
            static_cast<std::uint16_t>(current | al_error));
    write16(registers_, al_status_code,
            target == operational ? 0x001D : 0x0017);
  }
}

void VirtualServo::respondToMailbox(std::span<const std::uint8_t> request) {
  constexpr std::size_t sdo_message_size = 16;
  if (request.size() < sdo_message_size || read16(request, 0) < 10 ||
      (request[5] & 0x0F) != 3 || (request[7] & 0xF0) != 0x20 ||
      (state() & 0x0F) == init || registers_[0x0806] == 0 ||
      registers_[0x080E] == 0) {
    return;
  }
  auto reply = std::span(registers_).subspan(mailbox_in, mailbox_size);
  std::ranges::fill(reply, 0);
  write16(reply, 0, 10);
  reply[5] = request[5];
  reply[7] = 0x30; // CoE SDO response
  const auto index = read16(request, 9);
  const auto subindex = request[11];
  write16(reply, 9, index);
  reply[11] = subindex;

  // Default to SDO abort: object does not exist
  reply[8] = 0x80;
  write32(reply, 12, 0x06020000);
  if (request[8] == 0x40) {
    unsigned size = 0;
    std::uint32_t value = 0;
    if ((index == 0x1C12 || index == 0x1C13) && subindex <= 1) {
      size = subindex == 0 ? 1 : 2;
      value = subindex == 0 ? 1U : (index == 0x1C12 ? 0x1600U : 0x1A00U);
    } else if ((index == 0x1600 || index == 0x1A00) && subindex <= 1) {
      size = subindex == 0 ? 1 : 4;
      value =
          subindex == 0 ? 1U : (index == 0x1600 ? 0x60400010U : 0x60410010U);
    } else if (index == demo_object && subindex == 0) {
      size = 4;
      value = object_value_;
    }
    if (size != 0) {
      reply[8] = static_cast<std::uint8_t>(0x43U | ((4U - size) << 2));
      write32(reply, 12, value);
    }
  } else if (request[8] == 0x23 && index == demo_object && subindex == 0) {
    object_value_ = read32(request, 12);
    reply[8] = 0x60;
    write32(reply, 12, 0);
  }
  if (reply[8] == 0x80) {
    ++sdo_aborts;
  }
  registers_[mailbox_status] |= mailbox_full;
}

void VirtualServo::writeRegisters(std::uint16_t address,
                                  std::span<const std::uint8_t> data) {
  auto registers = std::span(registers_);
  if (address == al_control && data.size() >= 2) {
    setAlState(read16(data, 0));
  } else if (address == eeprom_control && data.size() == 6 &&
             read16(data, 0) == 0x0100) {
    const auto offset = 2ULL * read32(data, 2);
    if (offset > eeprom_.size() - 4) {
      write16(registers_, eeprom_control, 0x2000);
      return;
    }
    const auto block =
        std::span(eeprom_).subspan(static_cast<std::size_t>(offset), 4);
    std::ranges::copy(block, registers.subspan(eeprom_data).begin());
    write16(registers_, eeprom_control, 0);
  } else if (address == mailbox_out) {
    respondToMailbox(data);
  } else {
    std::ranges::copy(data, registers.subspan(address).begin());
  }
}

std::optional<std::uint32_t> VirtualServo::pdoAddress(std::uint16_t sm,
                                                      std::uint16_t physical,
                                                      std::uint8_t type) const {
  if (read16(registers_, sm) != physical || read16(registers_, sm + 2U) != 2 ||
      (registers_[sm + 6U] & 1) == 0) {
    return std::nullopt;
  }
  for (std::size_t offset = fmmu_base; offset < fmmu_base + 64U; offset += 16) {
    if (read16(registers_, offset + 8) == physical &&
        read16(registers_, offset + 4) == 2 && registers_[offset + 6] == 0 &&
        registers_[offset + 7] == 7 && registers_[offset + 10] == 0 &&
        registers_[offset + 11] == type && (registers_[offset + 12] & 1) != 0) {
      return read32(registers_, offset);
    }
  }
  return std::nullopt;
}

std::uint16_t VirtualServo::transferPdos(std::uint32_t address,
                                         std::span<std::uint8_t> data) {
  ++process_frames;
  const auto al_state = static_cast<unsigned>(state() & 0x0F);
  const auto output = pdoAddress(output_sm, output_pdo, 2);
  const auto input = pdoAddress(input_sm, input_pdo, 1);
  if ((al_state != safe_op && al_state != operational) || !output || !input ||
      data.size() < 2 || *output < address || *input < address ||
      *output - address > data.size() - 2 ||
      *input - address > data.size() - 2) {
    return 0;
  }
  if (al_state == operational) {
    last_output = read16(data, *output - address);
  }
  write16(data, *input - address, input_word);
  clock_ns_ += sync0Cycle();
  write32(registers_, system_time, static_cast<std::uint32_t>(clock_ns_));
  write32(registers_, system_time + 4,
          static_cast<std::uint32_t>(clock_ns_ >> 32));
  return process_wkc;
}

std::uint16_t VirtualServo::handleDatagram(std::uint8_t command,
                                           std::uint16_t adp, std::uint16_t ado,
                                           std::span<std::uint8_t> data) {
  const auto logical = (static_cast<std::uint32_t>(ado) << 16) | adp;
  if (command == lrw) {
    return transferPdos(logical, data);
  }
  if (command == lrd && logical == 0x09000000 && data.size() == 1) {
    data.front() = registers_[mailbox_status] & mailbox_full;
    return 1;
  }

  const bool addressed =
      adp != 0 && adp == read16(registers_, station_address_register);
  const bool write = command == bwr || (command == apwr && adp == 0) ||
                     (command == fpwr && addressed);
  const bool read = command == brd || (command == aprd && adp == 0) ||
                    ((command == fprd || command == frmw) && addressed) ||
                    (command == armw && adp == 0 && ado == system_time);
  if ((!read && !write) || data.size() > registers_.size() - ado) {
    return 0;
  }
  if (write) {
    writeRegisters(ado, data);
  } else {
    std::ranges::copy(std::span(registers_).subspan(ado, data.size()),
                      data.begin());
    if (ado == mailbox_in) {
      registers_[mailbox_status] &= static_cast<std::uint8_t>(~mailbox_full);
    }
  }
  return 1;
}

std::vector<std::uint8_t>
VirtualServo::exchange(std::span<const std::uint8_t> frame) {
  if (frame.size() < frame_header_size || frame.size() > max_frame_size ||
      frame[12] != 0x88 || frame[13] != 0xA4) {
    return {};
  }
  const auto protocol = read16(frame, ethernet_header_size);
  const auto end = frame_header_size + (protocol & size_mask);
  if ((protocol & 0xF800) != 0x1000 || end > frame.size() ||
      end == frame_header_size) {
    return {};
  }

  std::vector<DatagramExtent> extents;
  std::size_t offset = frame_header_size;
  while (offset < end) {
    if (end - offset < datagram_overhead || frame[offset] > frmw) {
      return {};
    }
    const auto flags = read16(frame, offset + 6);
    const auto length = static_cast<std::size_t>(flags & size_mask);
    const auto next = offset + datagram_overhead + length;
    if ((flags & 0x3800) != 0 || next > end ||
        ((flags & next_datagram_bit) != 0) != (next < end)) {
      return {};
    }
    extents.push_back({offset, length});
    offset = next;
  }

  std::vector<std::uint8_t> reply(frame.begin(), frame.end());
  reply.resize(std::max(min_frame_size, reply.size()));
  const auto previous_process_count = process_frames;
  for (const auto &extent : extents) {
    auto datagram = std::span(reply).subspan(extent.offset);
    const auto command = datagram[0];
    const auto adp = read16(datagram, 2);
    const auto ado = read16(datagram, 4);
    auto data = datagram.subspan(datagram_header_size, extent.length);
    const auto wkc = handleDatagram(command, adp, ado, data);
    const auto wkc_offset = datagram_header_size + extent.length;
    write16(datagram, wkc_offset,
            static_cast<std::uint16_t>(read16(datagram, wkc_offset) + wkc));
    if (incrementsAdp(command)) {
      write16(datagram, 2, static_cast<std::uint16_t>(adp + 1U));
    }
  }
  if (drop_process_reply && process_frames != previous_process_count) {
    return {};
  }
  return reply;
}

} // namespace ecml::test
