cmake_minimum_required(VERSION 3.20)
project(apu_haptic_test C)
set(CMAKE_C_STANDARD 11)
# apu_haptic - the game's sound into a pad's haptics (src/apu/apu_haptic.c:
# which voices, which side, the title's gains, nothing while unwanted) and
# the feed the pads read it from (src/platform/haptic_feed.c: the ring, a
# reader's start, its gaps and restarts, the roles' levels). Pure; compiled
# in rather than the runtime built:
#   cmake -S tests/apu_haptic -B build-apu-haptic && cmake --build build-apu-haptic
#   ctest --test-dir build-apu-haptic
add_executable(apu_haptic_test test_main.c
    ../../src/apu/apu_haptic.c ../../src/platform/haptic_feed.c)
target_include_directories(apu_haptic_test PRIVATE ../../src/apu ../../src/platform)
if(NOT WIN32)
    target_link_libraries(apu_haptic_test PRIVATE m)
endif()
enable_testing()
add_test(NAME apu_haptic COMMAND apu_haptic_test)
