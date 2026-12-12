# input_haptics - the DualSense's haptics: the title's two motor levels as two
# voice-coil waveforms (src/input/haptics_synth.c: frequency by level, the
# sides, the follower, the thump, the soft clip, RECOMP_INPUT_HAPTICS_TUNE),
# and the Bluetooth output report around them (src/input/dualsense_report.c:
# layout, sample packing, CRC); the game's sound as the coils play it
# (haptics_sound.c: what passes, what is felt, the gain); the adaptive
# triggers' plan and payload (ds5_triggers.c). Pure arithmetic, no device, no
# SDL, no clock, so it builds and runs on every host:
#   cmake --build <build> --target input_haptics_test && ctest -R input_haptics

set(INPUT_SRC ${CMAKE_CURRENT_LIST_DIR}/../../src/input)
add_executable(input_haptics_test
    test_main.c
    ${INPUT_SRC}/haptics_synth.c
    ${INPUT_SRC}/haptics_sound.c
    ${INPUT_SRC}/ds5_triggers.c
    ${INPUT_SRC}/dualsense_report.c)
target_include_directories(input_haptics_test PRIVATE ${INPUT_SRC})
if(NOT WIN32)
    target_link_libraries(input_haptics_test PRIVATE m)
endif()
enable_testing()
add_test(NAME input_haptics COMMAND input_haptics_test)
