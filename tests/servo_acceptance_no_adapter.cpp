#include "servo_acceptance_master.hpp"

namespace ecml::test {

std::unique_ptr<ServoMaster> makeServoMaster(VirtualServo &) { return nullptr; }

} // namespace ecml::test
