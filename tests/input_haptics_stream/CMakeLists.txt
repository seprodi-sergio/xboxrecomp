# input_haptics_stream - a DualSense's Bluetooth haptics stream
# (src/input/dualsense.c) with its reports caught on their way out
# (xbox_Ds5OpenTest) instead of a pad: nothing sent while there is nothing to
# play; while a level is held, 93.75 reports a second, each well formed (id,
# packets, CRC) and counted on; after a stop, silence and then no reports; a
# level nobody renews falls silent; a close while playing ends within
# DS5_END_REPORTS; a pad that takes no reports is given up on. Real SDL
# threads and clocks, no device, so it runs anywhere SDL does:
#   cmake --build <build> --target input_haptics_stream_test && ctest -R input_haptics_stream

set(INPUT_SRC ${CMAKE_CURRENT_LIST_DIR}/../../src/input)
find_package(SDL2 REQUIRED)
add_executable(input_haptics_stream_test test_main.c)
target_include_directories(input_haptics_stream_test PRIVATE ${INPUT_SRC})
target_link_libraries(input_haptics_stream_test PRIVATE xbox_input platform SDL2::SDL2)
enable_testing()
add_test(NAME input_haptics_stream COMMAND input_haptics_stream_test)
set_tests_properties(input_haptics_stream PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
