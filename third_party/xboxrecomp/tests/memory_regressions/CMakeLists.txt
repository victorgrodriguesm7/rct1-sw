cmake_minimum_required(VERSION 3.20)
project(memory_regressions_test C)
# Cross-platform, like tests/kernel_bridge: the heap and the memory bridge are
# the same code on both hosts.
set(CMAKE_C_STANDARD 11)
add_subdirectory(../.. runtime)
add_executable(memory_regressions_test test_main.c)
target_include_directories(memory_regressions_test PRIVATE ../../src/kernel ../../src/usb)
target_link_libraries(memory_regressions_test PRIVATE xboxrecomp)
enable_testing()

set(XBE ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/conformance/test.xbe)
# One process per mode: the switches are read once and cached, so they cannot be
# flipped inside a run.
add_test(NAME memory_regressions_default COMMAND memory_regressions_test default ${XBE})
add_test(NAME memory_regressions_retail_flags_off COMMAND memory_regressions_test default ${XBE})
set_tests_properties(memory_regressions_retail_flags_off PROPERTIES
    ENVIRONMENT "RECOMP_RETAIL_VM=0;RECOMP_RETAIL_CONTIG=0")
add_test(NAME memory_regressions_heap_split_off COMMAND memory_regressions_test heap-split-off ${XBE})
add_test(NAME memory_regressions_heap_reclaim COMMAND memory_regressions_test heap-reclaim ${XBE})
add_test(NAME memory_regressions_contig_avoid_image COMMAND memory_regressions_test contig-avoid-image ${XBE})
add_test(NAME memory_regressions_ext_vma COMMAND memory_regressions_test ext-vma ${XBE})
add_test(NAME memory_regressions_ext_vma_128 COMMAND memory_regressions_test ext-vma-128 ${XBE})
add_test(NAME memory_regressions_retail_vm COMMAND memory_regressions_test retail-vm ${XBE})
add_test(NAME memory_regressions_retail_contig COMMAND memory_regressions_test retail-contig ${XBE})
add_test(NAME memory_regressions_guest_cs COMMAND memory_regressions_test guest-cs ${XBE})
add_test(NAME memory_regressions_device_object COMMAND memory_regressions_test device-object ${XBE})
add_test(NAME memory_regressions_retail_launch_stack COMMAND memory_regressions_test launch-stack ${XBE})
