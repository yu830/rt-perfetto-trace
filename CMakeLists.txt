cmake_minimum_required(VERSION 3.16)
project(rt_perfetto_trace C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(rt_trace STATIC
    firmware/src/ringbuf_spsc.c
    firmware/src/trace_core.c
    firmware/src/timestamp_dwt.c
    firmware/ports/rtthread/rt_trace_rtthread.c
)
target_include_directories(rt_trace PUBLIC
    firmware/include
    firmware/ports/freertos
    firmware/ports/rtthread
)
target_compile_options(rt_trace PRIVATE -Wall -Wextra -Werror)

enable_testing()

add_executable(test_core_and_ports tests/unit/test_core_and_ports.c)
target_link_libraries(test_core_and_ports PRIVATE rt_trace)
target_compile_options(test_core_and_ports PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_core_and_ports PRIVATE -fsanitize=address,undefined)
add_test(NAME unit_core_and_ports COMMAND test_core_and_ports ${CMAKE_BINARY_DIR}/ports_scenario.rtbin)

add_executable(test_spsc_stress tests/host_tsan/test_spsc_stress.c)
target_link_libraries(test_spsc_stress PRIVATE rt_trace pthread)
target_compile_options(test_spsc_stress PRIVATE -Wall -Wextra -Werror -O2)
add_test(NAME bench_spsc_stress COMMAND test_spsc_stress ${CMAKE_BINARY_DIR}/stress_scenario.rtbin)

add_test(NAME e2e_perfetto_pipeline
    COMMAND python3 ${CMAKE_SOURCE_DIR}/host/analyzer/perfetto_pipeline.py
            ${CMAKE_BINARY_DIR}/ports_scenario.rtbin
            ${CMAKE_BINARY_DIR}/ports_scenario.pftrace
            --json-report ${CMAKE_BINARY_DIR}/ports_report.json
)
set_tests_properties(e2e_perfetto_pipeline PROPERTIES DEPENDS unit_core_and_ports)
