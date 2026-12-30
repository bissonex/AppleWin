# test_isa16: AppleWin's 65C02 core only. machine_test: the full emulated machine.
add_executable(test_isa16 test_isa16.cpp)
target_include_directories(test_isa16 PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(test_isa16 PRIVATE -w -O2)

add_executable(machine_test machine_test.cpp)
target_compile_options(machine_test PRIVATE -w)
target_link_libraries(machine_test PRIVATE common2 appleii apple2roms ${NETWORK_LIBRARIES})
