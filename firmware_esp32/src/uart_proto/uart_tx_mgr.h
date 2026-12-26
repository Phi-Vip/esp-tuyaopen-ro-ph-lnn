#pragma once

/**
 * @file uart_tx_mgr.h
 * @brief Quản lý hàng đợi phát khung UART 9 byte (0x12, 0x22), chờ ACK 500 ms và Retry 3 lần (Core 1, Prio 11).
 *
 * Trách nhiệm của module (Phase 3 - Mục 3.2.B):
 *  - Duy trì hàng đợi FIFO `tx_cmd_queue` đóng gói khung 9 byte chiều ESP32 -> Main MCU (DIR = 0x02).
 *  - Thực thi cơ chế chờ khung xác nhận 500 ms + Retry tối đa 3 lần (không dùng Heartbeat định kỳ):
 *      + Lệnh 0x12: Đối chiếu đúng nhóm phản hồi (0x11/0x13/0x15/0x16) và kiểm tra ngữ nghĩa
 *        (giá trị đích đã khớp HOẶC Main MCU bật cờ lỗi Safety Override).
 *      + Lệnh 0x22 (D0=0x00): Chờ Main MCU xả đủ 6 nhóm trạng thái (hỗ trợ giãn cách 50–100 ms/khung).
 *      + Lệnh 0x22 (D0=0x21): Phát ưu tiên đầu hàng đợi, không chờ ACK để kịp trả lời trước khi reboot.
 *  - Khi hết 3 lần Retry vẫn không thành công: Hủy fail-fast (không treo Queue), gọi hook hoàn tác
 *    trạng thái Shadow về App và báo sự cố mất giao tiếp cho tầng reliability (Phase 5).
 *  - Tự động xếp hàng 1 gói 0x22 (D0=0x00) mỗi khi mạng chuyển sang trạng thái RO_NET_STATE_CLOUD_ONLINE.
 */

#include <stdbool.h>
#include <stdint.h>

#include "app_config.h"
#include "dp_schema.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tuya_bridge/tuya_net_mgr.h"
#include "tuya_cloud_types.h"
#include "uart_proto/uart_parser.h"

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/* Mã Sub-CMD Cho Lệnh 0x12 (Control) & 0x22 (Query / ACK) — DIR = 0x02       */
/* -------------------------------------------------------------------------- */

typedef enum {
    UART_CTRL_SWITCH_HOT     = 0x01U, /* D1: 0/1 -> chờ khung 0x11 (chịu Safety Override E0..E5) */
    UART_CTRL_SWITCH_COLD    = 0x02U, /* D1: 0/1 -> chờ khung 0x11                               */
    UART_CTRL_CHILD_LOCK     = 0x03U, /* D1: 0/1 -> chờ khung 0x11                               */
    UART_CTRL_WASH           = 0x04U, /* D1: 0/1 -> chờ khung 0x11                               */
    UART_CTRL_TEMP_LEVEL     = 0x05U, /* D1: cấp 1..4, D2: 40..95°C (bước 5) -> chờ khung 0x13   */
    UART_CTRL_PH_POWER_LEVEL = 0x06U, /* D1: cấp 1..6 -> chờ khung 0x11                          */
    UART_CTRL_RESET_FILTER   = 0x07U, /* D1: lõi 1..4 -> chờ khung 0x16 (về 100%)                */
    UART_CTRL_VOL_LEVEL      = 0x08U  /* D1: cấp 1..4, D2: 15..100 (x10 mL, bước 5) -> chờ 0x15  */
} uart_ctrl_subcmd_t;

typedef enum {
    UART_QUERY_SUB_ALL_GROUPS   = 0x00U, /* Hỏi đồng bộ toàn bộ 6 nhóm (0x11, 0x13..0x17)        */
    UART_QUERY_SUB_ACK_WIFI_RST = 0x21U  /* ACK xác nhận đã nhận lệnh Reset Wi-Fi 0x21 từ MCU    */
} uart_query_subcmd_t;

/* Mặt nạ các lỗi phần cứng cấm gia nhiệt (Bit 0..5: E0..E5) kích hoạt Safety Override trên Main MCU */
#define UART_HEATING_BLOCK_FAULT_MASK   (RO_FAULT_E0_BOARD_COMM     | \
                                         RO_FAULT_E1_WATER_OVERFLOW | \
                                         RO_FAULT_E2_LOW_FLOW       | \
                                         RO_FAULT_E3_TEMP_SENSOR    | \
                                         RO_FAULT_E4_NO_HEATING     | \
                                         RO_FAULT_E5_OVERHEAT_STEAM)

/* Sức chứa hàng đợi lệnh TX và hàng đợi khớp ACK nội bộ */
#define UART_TX_CMD_QUEUE_LEN           16U
#define UART_TX_ACK_QUEUE_LEN           8U

/* -------------------------------------------------------------------------- */
/* Cấu Trúc Hợp Đồng Báo Lỗi Fail-Fast & Cấu Hình Kết Nối Module              */
/* -------------------------------------------------------------------------- */

/**
 * @brief Thông tin chi tiết khi một lệnh 0x12 hoặc 0x22 (D0=0x00) thất bại sau 3 lần Retry.
 */
typedef struct {
    uint8_t cmd;                /* UART_CMD_CONTROL (0x12) hoặc UART_CMD_QUERY_OR_ACK (0x22) */
    uint8_t d0;                 /* Sub-CMD đã gửi (0x01..0x08 hoặc 0x00)                     */
    uint8_t d1;                 /* Tham số D1 đã gửi                                         */
    uint8_t d2;                 /* Tham số D2 đã gửi                                         */
    uint8_t retries_attempted;  /* Số lần đã phát lại (tối đa RO_UART_TX_MAX_RETRIES = 3)    */
    bool    mcu_silent;         /* true = Main MCU hoàn toàn không trả nhóm đích (đứt/treo)  */
} uart_tx_fail_info_t;

/**
 * @brief Callback xử lý hậu quả Fail-Fast (hoàn tác UI Shadow ở Phase 3.C / bật Bit 8 ở Phase 5).
 */
typedef void (*uart_tx_fail_cb_t)(const uart_tx_fail_info_t *info);

/**
 * @brief Callback tùy chọn ghi đè hàm gửi vật lý qua UART2 (mặc định NULL sẽ gọi hal_uart_write).
 * Mở sẵn để kiểm thử đơn vị (Unit Test) bắt chính xác từng khung 9 byte phát ra.
 */
typedef int (*uart_tx_raw_write_fn_t)(const uint8_t *data, size_t len);

/**
 * @brief Cấu hình các hook phản hồi của uart_tx_mgr.
 */
typedef struct {
    uart_tx_fail_cb_t      on_ctrl_fail_rollback_cb; /* Phase 3.C: hoàn tác Shadow cũ lên App khi 0x12 fail */
    uart_tx_fail_cb_t      on_comm_lost_cb;          /* Phase 5: bật cờ Bit 8 (mcu_comm_lost) khi MCU im lặng*/
    uart_tx_raw_write_fn_t raw_write_fn;             /* NULL = dùng hal_uart_write() mặc định               */
} uart_tx_cfg_t;

/**
 * @brief Bộ đếm thống kê chất lượng đường truyền UART2 chiều phát.
 */
typedef struct {
    uint32_t frames_sent;           /* Tổng số khung 9 byte thực tế đã đẩy xuống UART2 (gồm cả retry) */
    uint32_t ctrl_acked;            /* Số lệnh 0x12 được Main MCU xác nhận khớp giá trị đích           */
    uint32_t safety_overrides;      /* Số lệnh 0x12 bị Main MCU từ chối hợp lệ do cờ lỗi Safety        */
    uint32_t query_all_completed;   /* Số phiên hỏi đồng bộ 0x22 (D0=0x00) nhận đủ 6 nhóm             */
    uint32_t retries_sent;          /* Tổng số lần phải phát lại (Retry) do quá hạn 500 ms             */
    uint32_t fail_fast_aborts;      /* Số lệnh bị hủy fail-fast sau khi hết 3 lần Retry                */
    uint32_t tx_queue_drops;        /* Số yêu cầu bị từ chối do hàng đợi tx_cmd_queue đầy              */
} uart_tx_stats_t;

/* -------------------------------------------------------------------------- */
/* API Public                                                                 */
/* -------------------------------------------------------------------------- */

/**
 * @brief Khởi tạo hàng đợi `tx_cmd_queue`, hàng đợi nhận ACK và lưu cấu hình callback.
 *
 * @param[in] cfg Cấu hình callback (có thể truyền NULL khi test độc lập).
 * @return OPRT_OK nếu thành công, mã lỗi nếu thiếu tài nguyên tạo Queue.
 */
OPERATE_RET uart_tx_init(const uart_tx_cfg_t *cfg);

/**
 * @brief Khởi chạy `task_uart_tx` ghim trên Core 1 (Priority 11, Stack 3 KB).
 *
 * @return OPRT_OK nếu thành công, mã lỗi nếu chưa gọi uart_tx_init() hoặc lỗi tạo task.
 */
OPERATE_RET uart_tx_start(void);

/**
 * @brief Đóng gói khung 9 byte chiều ESP32 -> Main MCU (DIR = 0x02) kèm tính Checksum.
 *
 * @param[in]  cmd       UART_CMD_CONTROL (0x12) hoặc UART_CMD_QUERY_OR_ACK (0x22).
 * @param[in]  d0..d3    4 byte payload (byte không dùng truyền 0x00).
 * @param[out] out_frame Mảng 9 byte nhận kết quả `[0xA0, 0x02, cmd, d0..d3, chk, 0xAF]`.
 * @return OPRT_OK nếu hợp lệ, OPRT_INVALID_PARM nếu sai mã lệnh hoặc con trỏ NULL.
 */
OPERATE_RET uart_tx_build_frame(uint8_t cmd,
                                uint8_t d0,
                                uint8_t d1,
                                uint8_t d2,
                                uint8_t d3,
                                uint8_t out_frame[UART_PROTO_FRAME_LEN]);

/**
 * @brief Kiểm tra biên tham số và xếp hàng lệnh điều khiển/cài đặt `0x12` vào `tx_cmd_queue` (FIFO).
 *
 * Hàm non-blocking (timeout = 0), an toàn khi gọi từ task_dp_engine, eco_scheduler hoặc callback.
 *
 * @param[in] sub_cmd Mã chức năng D0 (0x01..0x08).
 * @param[in] d1      Tham số D1 (0/1 cho công tắc, 1..4 cho cấp nhiệt/lưu lượng/lõi, 1..6 cho pH).
 * @param[in] d2      Tham số D2 (40..95°C cho nhiệt, 15..100 [x10 mL] cho lưu lượng, 0 cho lệnh khác).
 * @return OPRT_OK nếu đã vào hàng đợi, OPRT_INVALID_PARM nếu sai miền giá trị, OPRT_COM_ERROR nếu Queue đầy.
 */
OPERATE_RET uart_tx_enqueue_ctrl(uart_ctrl_subcmd_t sub_cmd, uint8_t d1, uint8_t d2);

/**
 * @brief Xếp hàng lệnh `0x22 (D0 = 0x00)` yêu cầu Main MCU xả đồng bộ toàn bộ 6 nhóm trạng thái.
 *
 * Tự động chống xếp trùng nếu trong hàng đợi đã có 1 yêu cầu Query All đang chờ phát.
 */
OPERATE_RET uart_tx_enqueue_query_all(void);

/**
 * @brief Xếp hàng ưu tiên (đầu Queue) gói ACK `0x22 (D0 = 0x21)` xác nhận lệnh Reset Wi-Fi từ Main MCU.
 *
 * Tương thích trực tiếp chữ ký `uart_parser_send_rst_ack_cb_t` của `uart_parser`.
 */
OPERATE_RET uart_tx_enqueue_wifi_reset_ack(void);

/**
 * @brief Nhận khung nhóm trạng thái từ `task_uart_rx` để đối chiếu mở khóa lệnh đang chờ ACK.
 *
 * Tương thích trực tiếp chữ ký `uart_parser_tx_ack_cb_t` của `uart_parser` (non-blocking).
 */
void uart_tx_on_rx_group_frame(const mcu_group_frame_t *frame);

/**
 * @brief Lắng nghe chuyển trạng thái mạng từ `tuya_net_mgr`; tự bắn `0x22 (D0=0x00)` khi vừa lên `CLOUD_ONLINE`.
 *
 * Tương thích trực tiếp chữ ký `ro_net_state_cb_t` của `tuya_net_mgr` (an toàn gọi từ Core 0).
 */
void uart_tx_on_net_state_change(ro_net_state_t new_state);

/**
 * @brief Thực thi đồng bộ 1 lệnh đầu hàng đợi `tx_cmd_queue` (dùng nội bộ bởi `task_uart_tx` và hỗ trợ Unit Test).
 *
 * @param[in] wait_queue_ms Thời gian chờ lấy lệnh từ `tx_cmd_queue` (0 = lấy ngay nếu có).
 * @return true nếu có 1 lệnh đã được lấy ra xử lý, false nếu hàng đợi rỗng.
 */
bool uart_tx_step_once(uint32_t wait_queue_ms);

/**
 * @brief Đọc bản sao bộ đếm thống kê hoạt động của trình quản lý truyền UART.
 */
OPERATE_RET uart_tx_get_stats(uart_tx_stats_t *out_stats);

/**
 * @brief Lấy TaskHandle_t của `task_uart_tx` để `task_sys_monitor` đo Stack High Watermark.
 */
TaskHandle_t uart_tx_get_task_handle(void);

#ifdef __cplusplus
}
#endif
