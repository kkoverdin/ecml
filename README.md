# ecml

ecml is a C++ library for real-time communication in embedded systems.

---

## features

* C++20 support
* No external dependencies

---

## requirements

* Linux, CMake 3.25+, Ninja, and a C++20 compiler

## Pre-hardware acceptance tests

```sh
cmake --preset debug -DECML_ENABLE_CLANG_TIDY=OFF
cmake --build --preset debug
ctest --preset pre-hardware
```

The virtual servo tests fail until the master is connected to
`VirtualServo::exchange` through the [test adapter](tests/servo_acceptance_master.hpp).
Pass the adapter source to CMake with
`-DECML_SERVO_ACCEPTANCE_ADAPTER=/absolute/path/to/adapter.cpp`.
