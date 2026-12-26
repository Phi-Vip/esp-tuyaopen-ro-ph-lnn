#pragma once

/**
 * @file app_config.h
 * @brief Hằng số cấu hình toàn cục cho firmware ESP32 máy lọc nước RO thông minh.
 *
 * CẢNH BÁO BẢO MẬT: Tuyệt đối KHÔNG khai báo TuyaOpen Dedicated License (UUID/AuthKey),
 * LocalKey hoặc mật khẩu Wi-Fi trong file này để tránh lộ khóa lên Git.
 */

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/* Định danh Sản phẩm & Firmware (Tuya Dev Platform — Region AY Singapore)    */
/* -------------------------------------------------------------------------- */
#define RO_PRODUCT_ID                   "wni0br8molrcsjmo"
#define RO_FIRMWARE_NAME                "firm_ro_purifier_esp32"
#define RO_FIRMWARE_KEY                 "keyh4r7ygnjjpnq5"
#define RO_FW_VERSION                   "1.0.0"

/* -------------------------------------------------------------------------- */
/* Sơ đồ chân phần cứng — ESP32-WROOM-32E-N8                                  */
/* CẢNH BÁO PHẦN CỨNG:                                                        */
/*  - UART2 (GPIO21/22) chỉ chịu mức logic 3.3V, cấm nối trực tiếp 5V từ MCU. */
/*  - GPIO2 là Strapping Pin: chỉ đấu LED tích cực cao kéo xuống GND qua trở, */
/*    cấm kéo lên 3.3V vì sẽ làm chip kẹt chế độ nạp ROM khi cấp nguồn.       */
/* -------------------------------------------------------------------------- */
#define RO_UART2_PORT_NUM               2
#define RO_UART2_TX_PIN                 21
#define RO_UART2_RX_PIN                 22
#define RO_UART2_BAUDRATE               115200
#define RO_UART2_HW_RX_BUF_BYTES        2048
/* Khung TX sang Main MCU chi co dinh 9 byte -> 512 B du an toan ma tiet kiem 1.5 KB SRAM */
#define RO_UART2_HW_TX_BUF_BYTES        512
#define RO_UART2_EVT_QUEUE_LEN          16

#define RO_LED_NET_GPIO                 2   /* LED báo mạng (Active-High xuống GND qua trở) */
#define RO_BTN_RESET_GPIO               0   /* Nút BOOT/Reset Wi-Fi trên kit (Active-Low)   */
#define RO_BTN_DEBOUNCE_MS              50U
#define RO_BTN_RESET_HOLD_MS            5000U

/* Chu kỳ chớp LED trạng thái mạng (ms) */
#define RO_LED_BLINK_BLE_HALF_MS        125U  /* Nửa chu kỳ 125 ms -> chớp nhanh 250 ms (BLE) */
#define RO_LED_BLINK_AP_HALF_MS         750U  /* Nửa chu kỳ 750 ms -> chớp chậm 1500 ms (AP)  */
#define RO_LED_BLINK_ERR_ON_MS          150U  /* Sáng ngắn 150 ms khi có Wi-Fi nhưng mất Cloud*/
#define RO_LED_BLINK_ERR_OFF_MS         1850U /* Tắt 1850 ms (tổng chu kỳ báo lỗi 2000 ms)    */

/* -------------------------------------------------------------------------- */
/* Phân lõi FreeRTOS, Độ ưu tiên & Ngân sách Stack (520 KB SRAM, không PSRAM) */
/*  - Core 0: Chuyên trách Wi-Fi/BLE/TLS và vòng lặp tuya_iot_yield().        */
/*  - Core 1: Chuyên trách UART2 9-byte, DP Engine và giám sát hệ thống       */
/*            để tải mạng TLS nặng không bao giờ làm rớt gói UART.            */
/* -------------------------------------------------------------------------- */
#define RO_CORE_NETWORK                 0
#define RO_CORE_APP                     1

/* Da can chinh dua tren chi so StackDu do thuc te qua BLE+TLS (van giu bien du >= 960..1700 B) */
#define RO_TASK_TUYA_IOT_STACK_BYTES    5632U
#define RO_TASK_TUYA_IOT_PRIO           10U

#define RO_TASK_UART_RX_STACK_BYTES     3072U
#define RO_TASK_UART_RX_PRIO            12U

#define RO_TASK_UART_TX_STACK_BYTES     2560U
#define RO_TASK_UART_TX_PRIO            11U

#define RO_TASK_DP_ENGINE_STACK_BYTES   4608U
#define RO_TASK_DP_ENGINE_PRIO          9U

#define RO_TASK_SYS_MON_STACK_BYTES     (3U * 1024U)
#define RO_TASK_SYS_MON_PRIO            6U

/* -------------------------------------------------------------------------- */
/* Thông số Thời gian, Múi giờ & Độ tin cậy Hệ thống                          */
/* -------------------------------------------------------------------------- */
#define RO_TIME_ZONE_STR                "+07:00"
#define RO_TIME_ZONE_SEC                (7 * 3600)
/* Muc log mac dinh INFO de an bot dong xanh la (ty D) cua SDK; go CLI 'ro_log debug' neu can soi sau */
#define RO_LOG_LEVEL_DEFAULT            TAL_LOG_LEVEL_INFO
#define RO_SYS_MON_PERIOD_MS            1000U
#define RO_SYS_MON_LOG_INTERVAL_SEC     30U
#define RO_MIN_FREE_HEAP_WARN_BYTES     (60U * 1024U) /* Ngưỡng báo động đỏ Heap < 60 KB */
#define RO_OTA_ROLLBACK_CONFIRM_MS      60000U        /* Cửa sổ thử tải 60s trước khi chốt OTA */

/* -------------------------------------------------------------------------- */
/* Hằng số Giao thức UART 9 Byte & Bộ lọc Cảm biến (Dùng chung Phase 3–4)     */
/* -------------------------------------------------------------------------- */
#define RO_UART_FRAME_LEN               9U
#define RO_UART_RX_RING_BUF_BYTES       512U
#define RO_UART_ACK_TIMEOUT_MS          500U   /* Chờ Main MCU phản hồi tối đa 500 ms */
#define RO_UART_TX_MAX_RETRIES          3U     /* Retry tối đa 3 lần trước khi Fail-Fast */

#define RO_TDS_DEADBAND_PPM             3U     /* Bỏ qua dao động nhiễu TDS < 3 ppm */
#define RO_TELEMETRY_THROTTLE_MS        20000U /* Giãn cách đẩy cảm biến lên Cloud: 20s */
#define RO_INACTIVITY_FLUSH_MS          30000U /* Chốt số liệu cuối phiên lọc sau 30s nghỉ */

#define RO_OFFLINE_PART_LABEL           "offline_buf"

#ifdef __cplusplus
}
#endif
