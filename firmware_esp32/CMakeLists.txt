##
# @file CMakeLists.txt
# @brief Cấu hình biên dịch ứng dụng TuyaOpen (tos.py) cho ESP32-WROOM-32E-N8.
##

set(APP_PATH ${CMAKE_CURRENT_LIST_DIR})
get_filename_component(APP_NAME ${APP_PATH} NAME)

# Danh sách file nguồn đang kích hoạt (Phase 1 + Phase 3 + Phase 4.A/4.B).
# Lưu ý Strict Scope: Các module còn lại của Phase 5 (reliability, factory_test)
# sẽ được thêm tuần tự khi triển khai tới mục đó.
set(APP_SRCS
    ${APP_PATH}/src/main/tuya_app_main.c
    ${APP_PATH}/src/hal/hal_board.c
    ${APP_PATH}/src/hal/hal_uart.c
    ${APP_PATH}/src/uart_proto/uart_parser.c
    ${APP_PATH}/src/uart_proto/uart_tx_mgr.c
    ${APP_PATH}/src/dp_engine/dp_confirm.c
    ${APP_PATH}/src/dp_engine/dp_shadow.c
    ${APP_PATH}/src/dp_engine/dp_filter.c
    ${APP_PATH}/src/dp_engine/eco_scheduler.c
    ${APP_PATH}/src/tuya_bridge/tuya_net_mgr.c
    ${APP_PATH}/src/tuya_bridge/tuya_dp_adapter.c
    ${APP_PATH}/src/tuya_bridge/tuya_time_sync.c
)

set(APP_INC
    ${APP_PATH}/include
    ${APP_PATH}/src
)

# Mở đường dẫn tới các component phần cứng ESP-IDF (UART2, GPIO, OTA, CoreDump, Partition)
# cho thư viện ứng dụng tuyaapp khi build trên nền tảng ESP32.
if(TOS_PROJECT_PLATFORM STREQUAL "ESP32")
    set(IDF_COMP_DIR "${TOP_SOURCE_DIR}/platform/ESP32/esp-idf/components")
    list(APPEND APP_INC
        ${IDF_COMP_DIR}/esp_driver_uart/include
        ${IDF_COMP_DIR}/esp_driver_gpio/include
        ${IDF_COMP_DIR}/esp_timer/include
        ${IDF_COMP_DIR}/esp_pm/include
        ${IDF_COMP_DIR}/app_update/include
        ${IDF_COMP_DIR}/esp_app_format/include
        ${IDF_COMP_DIR}/esp_bootloader_format/include
        ${IDF_COMP_DIR}/espcoredump/include
        ${IDF_COMP_DIR}/espcoredump/include/port/xtensa
        ${IDF_COMP_DIR}/espcoredump/include_core_dump
        ${IDF_COMP_DIR}/esp_partition/include
        ${IDF_COMP_DIR}/bootloader_support/include
    )
endif()

add_library(${EXAMPLE_LIB})

target_sources(${EXAMPLE_LIB}
    PRIVATE
        ${APP_SRCS}
)

target_include_directories(${EXAMPLE_LIB}
    PRIVATE
        ${APP_INC}
)
