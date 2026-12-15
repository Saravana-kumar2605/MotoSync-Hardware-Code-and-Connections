cmake_minimum_required(VERSION 3.16)
project(motosync_host_tests LANGUAGES CXX)

enable_testing()

add_executable(signal_test unit/signal_test.cpp)
target_include_directories(signal_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
set_target_properties(signal_test PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)

add_test(NAME signal_test COMMAND signal_test)

add_library(motosync_ble_payload_validation STATIC
    ../core/cluster_security/ble_payload_validation.cpp
)
target_include_directories(motosync_ble_payload_validation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_features(motosync_ble_payload_validation PUBLIC cxx_std_17)
set_target_properties(motosync_ble_payload_validation PROPERTIES CXX_EXTENSIONS NO)

add_executable(ble_payload_validation_test unit/ble_payload_validation_test.cpp)
target_link_libraries(ble_payload_validation_test PRIVATE motosync_ble_payload_validation)
add_test(NAME ble_payload_validation_test COMMAND ble_payload_validation_test
    "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ble_payloads.tsv"
    "${CMAKE_CURRENT_BINARY_DIR}/ble-decisions.txt")
add_test(NAME pinned_ble_payload_validation_test COMMAND ble_payload_validation_test
    "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/pinned_ble_payloads.tsv"
    "${CMAKE_CURRENT_BINARY_DIR}/pinned-ble-decisions.txt")

add_library(motosync_uart_record_validation STATIC
    ../core/cluster_security/uart_record_validation.cpp
)
target_include_directories(motosync_uart_record_validation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_features(motosync_uart_record_validation PUBLIC cxx_std_17)
set_target_properties(motosync_uart_record_validation PROPERTIES CXX_EXTENSIONS NO)

add_executable(uart_record_validation_test unit/uart_record_validation_test.cpp)
target_link_libraries(uart_record_validation_test PRIVATE motosync_uart_record_validation)
add_test(NAME uart_record_validation_test COMMAND uart_record_validation_test)

add_library(motosync_communication_freshness STATIC
    ../core/cluster_security/communication_freshness.cpp
    ../core/cluster_security/firmware_bridge.cpp
)
target_link_libraries(motosync_communication_freshness PUBLIC motosync_ble_payload_validation)
set_target_properties(motosync_communication_freshness PROPERTIES CXX_EXTENSIONS NO)

add_executable(communication_freshness_test unit/communication_freshness_test.cpp)
target_link_libraries(communication_freshness_test PRIVATE
    motosync_communication_freshness motosync_uart_record_validation
)
add_test(NAME communication_freshness_test COMMAND communication_freshness_test
    "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/ble_freshness.tsv"
    "${CMAKE_CURRENT_BINARY_DIR}/freshness-decisions.txt")

add_library(motosync_ble_device_access STATIC
    ../core/cluster_security/ble_device_access.cpp
)
target_include_directories(motosync_ble_device_access PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_features(motosync_ble_device_access PUBLIC cxx_std_17)
set_target_properties(motosync_ble_device_access PROPERTIES CXX_EXTENSIONS NO)

add_executable(ble_device_access_test unit/ble_device_access_test.cpp)
target_link_libraries(ble_device_access_test PRIVATE
    motosync_ble_device_access motosync_communication_freshness
)
add_test(NAME ble_device_access_test COMMAND ble_device_access_test)

add_executable(security_pipeline_test unit/security_pipeline_test.cpp)
target_link_libraries(security_pipeline_test PRIVATE
    motosync_ble_device_access motosync_communication_freshness
)
add_test(NAME security_pipeline_test COMMAND security_pipeline_test)

add_executable(firmware_bridge_test unit/firmware_bridge_test.cpp)
target_link_libraries(firmware_bridge_test PRIVATE
    motosync_communication_freshness motosync_uart_record_validation
)
add_test(NAME firmware_bridge_test COMMAND firmware_bridge_test)

add_executable(security_benchmark EXCLUDE_FROM_ALL benchmarks/security_benchmark.cpp)
target_link_libraries(security_benchmark PRIVATE
    motosync_ble_device_access motosync_communication_freshness motosync_uart_record_validation
)
