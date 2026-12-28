include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
    SYSTEM # ignore GoogleTest warnings with -werro
)

set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

option(ECML_BUILD_RAW_SOCKET_TESTS "Build tests requiring raw sockets and veth" OFF)
set(ECML_SERVO_ACCEPTANCE_ADAPTER "" CACHE FILEPATH
    "C++ file adapting the master under test to the virtual servo")

add_executable(ecml_tests 
    test_mac.cpp
    test_ethernet.cpp
    test_ethercat.cpp
    test_datagram.cpp
    test_frame.cpp
)

if(ECML_BUILD_RAW_SOCKET_TESTS)
    target_sources(ecml_tests PRIVATE test_rawsocket.cpp)
endif()

add_executable(ecml_pre_hardware_tests
    test_transaction.cpp
    test_wire_compatibility.cpp
    test_servo_acceptance.cpp
    servo_acceptance_device.cpp
    test_master.cpp
)
target_include_directories(ecml_pre_hardware_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

if(ECML_SERVO_ACCEPTANCE_ADAPTER)
    target_sources(ecml_pre_hardware_tests PRIVATE "${ECML_SERVO_ACCEPTANCE_ADAPTER}")
else()
    target_sources(ecml_pre_hardware_tests PRIVATE servo_acceptance_no_adapter.cpp)
endif()

foreach(test_target IN ITEMS ecml_tests ecml_pre_hardware_tests)
    target_link_libraries(${test_target} PRIVATE ecml ecml_warnings GTest::gtest_main)
    ecml_configure_static_analyzers(${test_target} ${ECML_ENABLE_CLANG_TIDY})
endforeach()

include(GoogleTest)
gtest_discover_tests(ecml_tests)
gtest_discover_tests(ecml_pre_hardware_tests
    PROPERTIES LABELS pre-hardware TIMEOUT 10
)
