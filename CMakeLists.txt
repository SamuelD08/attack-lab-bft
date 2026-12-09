cmake_minimum_required(VERSION 3.20)
project(attack_lab_bft)

set(CMAKE_CXX_STANDARD 20)

add_executable(attack_lab_bft
        src/main.cpp
        src/experiments/realistic_network.cpp
        src/experiments/realistic_network.h
)

add_compile_options(-Wall -Wextra -Wpedantic)

# Libraries
add_library(attacklab src/kv/kv_store.cpp
        src/protocol/message.cpp
        src/protocol/message.h
        src/crypto/signer.h
        src/crypto/fakeSigner.cpp
        src/crypto/fakeSigner.h
        src/sim/simulator.cpp
        src/sim/deliveryPolicy.h
        src/sim/simPolicy.cpp
        src/sim/simPolicy.h
        src/sim/counter.cpp
        src/sim/counter.h
        src/sim/trace.cpp
        src/sim/trace.h
        src/protocol/replica.cpp
        src/protocol/replica.h
        src/protocol/client.cpp
        src/protocol/client.h
        src/check/checker.h
        src/check/checker.cpp
        src/crypto/sodiumSigner.cpp
        src/crypto/sodiumSigner.h
)
target_include_directories(attacklab PUBLIC src)
target_link_libraries(attack_lab_bft PRIVATE PkgConfig::SODIUM attacklab)

# LIBSODIUM
find_package(PkgConfig REQUIRED)
pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)

# GTest - Test
include(FetchContent)
FetchContent_Declare(GTest GIT_REPOSITORY https://github.com/google/googletest.git GIT_TAG v1.18.0)
FetchContent_MakeAvailable(GTest)

enable_testing()
add_executable(unit_tests
        tests/test_setup.cpp
        tests/test_kv.cpp
        tests/test_message.cpp
        tests/test_fake_signer.cpp
        tests/test_simulator.cpp
        tests/test_delivery_policy.cpp
        tests/test_node.h
        tests/test_counter.cpp
        tests/test_trace.cpp
        tests/test_replica.cpp
        tests/test_commit_phase.cpp
        tests/test_pbft_round.cpp
        tests/test_client.cpp
        tests/test_checker.cpp
        tests/test_sodiumSigner.cpp
)
target_link_libraries(unit_tests PRIVATE GTest::gtest_main PkgConfig::SODIUM attacklab)
include(GoogleTest)
gtest_discover_tests(unit_tests)

# ctest --test-dir cmake-build-debug -R NAME --output-on-failure
add_test(NAME honest_runs COMMAND attack_lab_bft honest-runs)
add_test(NAME wrong_reply_attack COMMAND attack_lab_bft wrong-reply-attack)

# TOOLS
add_executable(tools tools/hello_sign.cpp)
target_link_libraries(tools PRIVATE PkgConfig::SODIUM)

