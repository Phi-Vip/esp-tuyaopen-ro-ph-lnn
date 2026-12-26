#pragma once

/**
 * @file uart_parser.h
 * @brief Bộ giải mã luồng UART cố định 9 byte phi đồng bộ (0xA0...0xAF) trên Core 1 (task_uart_rx).
 *
 * Trách nhiệm của module (Phase 3 - Mục 3.2.A):
 *  - Duy trì Ring-Buffer tĩnh 512 byte trên BSS đọc dữ liệu từ Event Queue của hal_uart.
 *  - Bắt khung cố định 9 byte chiều Main MCU -> ESP32 (DIR = 0x01) với cơ chế trượt 1 byte
 *    tự đồng bộ lại (resync) khi gặp nhiễu đường dây hoặc byte 0xA0 giả.
 *  - Điều phối 6 nhóm dữ liệu (0x11, 0x13..0x17) sang Queue của task_dp_engine / báo ACK cho
 *    uart_tx_mgr, và xử lý lệnh yêu cầu Reset Wi-Fi (0x21).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tuya_bridge/tuya_net_mgr.h"
#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/* Hằng số Khung Giao thức UART Cố định 9 Byte (0xA0 | DIR | CMD | D0..D3 | CHK | 0xAF) */
/* -------------------------------------------------------------------------- */
#define UART_PROTO_FRAME_LEN            RO_UART_FRAME_LEN
#define UART_PROTO_HDR_BYTE             0xA0U
#define UART_PROTO_TAIL_BYTE            0xAFU

#define UART_PROTO_DIR_MCU_TO_ESP       0x01U
#define UART_PROTO_DIR_ESP_TO_MCU       0x02U

/* Vị trí từng trường trong khung 9 byte */
#define UART_IDX_HDR                    0U
#define UART_IDX_DIR                    1U
#define UART_IDX_CMD                    2U
#define UART_IDX_D0                     3U
#define UART_IDX_D1                     4U
#define UART_IDX_D2                     5U
#define UART_IDX_D3                     6U
#define UART_IDX_CHK                    7U
#define UART_IDX_TAIL                   8U

/* Tập mã lệnh CMD hợp lệ (Byte 2) */
typedef enum {
    UART_CMD_STATUS_GROUP1  = 0x11U, /* MCU -> ESP: FLAGS, ph_power_level, fault 16-bit BE */
    UART_CMD_CONTROL        = 0x12U, /* ESP -> MCU: Điều khiển công tắc & cài đặt tham số  */
    UART_CMD_TEMP_LEVELS    = 0x13U, /* MCU -> ESP: 4 mức nhiệt nóng nhanh (40..95 °C)     */
    UART_CMD_TDS_VALUES     = 0x14U, /* MCU -> ESP: tds_in, tds_out (uint16 BE, ppm)       */
    UART_CMD_VOL_LEVELS     = 0x15U, /* MCU -> ESP: 4 mức lưu lượng (15..100 x 10 mL)      */
    UART_CMD_FILTER_LIFE    = 0x16U, /* MCU -> ESP: Tuổi thọ 4 tầng lõi lọc (0..100%)      */
    UART_CMD_WATER_TOTAL    = 0x17U, /* MCU -> ESP: Tổng nước tích lũy (uint16 BE, Lít)    */
    UART_CMD_WIFI_RESET     = 0x21U, /* MCU -> ESP: Yêu cầu Reset Wi-Fi từ phím cứng 5s    */
    UART_CMD_QUERY_OR_ACK   = 0x22U  /* ESP -> MCU: Hỏi đủ 6 nhóm (0x00) / ACK 0x21 (0x21) */
} uart_proto_cmd_t;

/* Mặt nạ cờ trạng thái trong byte D0 (FLAGS) của nhóm 0x11 */
#define UART_FLAG_SWITCH_HOT            (1U << 0)
#define UART_FLAG_SWITCH_COLD           (1U << 1)
#define UART_FLAG_CHILD_LOCK            (1U << 2)
#define UART_FLAG_WASH                  (1U << 3)

/* Chế độ ghép nối yêu cầu trong byte D0 của lệnh 0x21 */
#define UART_WIFI_RST_MODE_BLE          0x00U
#define UART_WIFI_RST_MODE_AP           0x01U

/* -------------------------------------------------------------------------- */
/* Cấu trúc Dữ liệu Hợp đồng Liên Module (uart_proto -> uart_tx_mgr / dp_engine) */
/* -------------------------------------------------------------------------- */

/**
 * @brief Gói dữ liệu nhóm trạng thái đã xác thực toàn vẹn để đẩy sang task_dp_engine.
 *
 * Giữ kích thước gọn (20 byte) để truyền trực tiếp theo giá trị (by-value) qua FreeRTOS Queue
 * mà không cần cấp phát động trên Heap.
 */
typedef struct {
    uint8_t  cmd;                           /* Mã nhóm: 0x11, 0x13, 0x14, 0x15, 0x16 hoặc 0x17 */
    uint8_t  payload[4];                    /* 4 byte dữ liệu D0..D3 đã tách sẵn               */
    uint8_t  raw[UART_PROTO_FRAME_LEN];     /* Nguyên khung 9 byte (0xA0..0xAF) phục vụ đối soát*/
    uint32_t rx_tick_ms;                    /* Mốc thời gian nhận gói (ms) cho bộ lọc Throttling*/
} mcu_group_frame_t;

/**
 * @brief Callback báo hiệu đường truyền UART vừa nhận được khung hợp lệ từ Main MCU.
 * Dùng cho module giám sát lỗi giao tiếp (Phase 5) tự xóa cờ Bit 8 (mcu_comm_lost).
 */
typedef void (*uart_parser_valid_rx_cb_t)(uint8_t cmd);

/**
 * @brief Callback chuyển tiếp khung nhóm trạng thái sang uart_tx_mgr để khớp ACK cho lệnh 0x12/0x22.
 */
typedef void (*uart_parser_tx_ack_cb_t)(const mcu_group_frame_t *frame);

/**
 * @brief Callback yêu cầu uart_tx_mgr xếp hàng gửi ngay gói ACK 0x22 (D0 = 0x21) khi nhận lệnh 0x21.
 */
typedef OPERATE_RET (*uart_parser_send_rst_ack_cb_t)(void);

/**
 * @brief Callback tùy chọn ghi đè hành động kích hoạt Reset Wi-Fi (mặc định NULL sẽ gọi tuya_net_mgr).
 */
typedef OPERATE_RET (*uart_parser_wifi_rst_cb_t)(ro_pair_mode_t mode);

/**
 * @brief Cấu hình kết nối đầu ra cho bộ parser (cho phép ghép nối mềm với Phase 3B, 3C và Phase 5).
 */
typedef struct {
    QueueHandle_t                 dp_group_queue;          /* Queue nhận mcu_group_frame_t của task_dp_engine */
    uart_parser_tx_ack_cb_t       on_tx_ack_frame_cb;      /* Hook báo ACK cho uart_tx_mgr (có thể NULL)      */
    uart_parser_send_rst_ack_cb_t send_wifi_reset_ack_cb;  /* Hook gửi ACK 0x22 (D0=0x21) qua uart_tx_mgr     */
    uart_parser_valid_rx_cb_t     on_valid_rx_cb;          /* Hook xóa lỗi mất giao tiếp Bit 8 (Phase 5)      */
    uart_parser_wifi_rst_cb_t     on_wifi_reset_req_cb;    /* NULL = gọi thẳng tuya_net_mgr_request_reset()   */
} uart_parser_cfg_t;

/**
 * @brief Bộ đếm chẩn đoán chất lượng đường truyền UART2 chiều nhận.
 */
typedef struct {
    uint32_t valid_frames;          /* Tổng số khung 9 byte hợp lệ đã giải mã thành công          */
    uint32_t resync_drop_bytes;     /* Số byte rác / 0xA0 giả đã trượt bỏ khi tự đồng bộ lại      */
    uint32_t checksum_errors;       /* Số khung đúng Header/DIR/CMD/Tail nhưng sai byte Checksum  */
    uint32_t dp_queue_drops;        /* Số khung nhóm bị rớt do Queue của task_dp_engine bị đầy    */
    uint32_t hw_fifo_overflows;     /* Số lần driver UART2 báo tràn HW FIFO hoặc Ring-Buffer đầy  */
    uint32_t invalid_payload_drops; /* Số khung đúng Checksum nhưng sai tham số biên (VD 0x21 D0) */
} uart_parser_stats_t;

/* -------------------------------------------------------------------------- */
/* Hàm Tiện ích & API Public                                                  */
/* -------------------------------------------------------------------------- */

/**
 * @brief Tính Checksum 8-bit chuẩn giao thức: Sum(DIR + CMD + D0..D3) & 0xFF.
 *
 * @param[in] frame Mảng 9 byte chứa khung UART (chỉ đọc từ frame[1] đến frame[6]).
 * @return Giá trị Checksum 1 byte.
 */
static inline uint8_t uart_parser_calc_chk(const uint8_t frame[UART_PROTO_FRAME_LEN])
{
    uint16_t sum = (uint16_t)frame[UART_IDX_DIR] +
                   (uint16_t)frame[UART_IDX_CMD] +
                   (uint16_t)frame[UART_IDX_D0]  +
                   (uint16_t)frame[UART_IDX_D1]  +
                   (uint16_t)frame[UART_IDX_D2]  +
                   (uint16_t)frame[UART_IDX_D3];
    return (uint8_t)(sum & 0xFFU);
}

/**
 * @brief Khởi tạo Ring-Buffer tĩnh 512 B, xóa bộ đếm và lưu cấu hình điều phối của parser.
 *
 * @param[in] cfg Con trỏ cấu hình Queue/Callback (truyền NULL nếu chạy chế độ độc lập/test).
 * @return OPRT_OK nếu thành công.
 */
OPERATE_RET uart_parser_init(const uart_parser_cfg_t *cfg);

/**
 * @brief Khởi chạy task_uart_rx ghim trên Core 1 (Priority 12, Stack 4 KB).
 *
 * Yêu cầu bắt buộc: Phải gọi hal_uart_init() và uart_parser_init() thành công trước đó.
 *
 * @return OPRT_OK nếu tạo task thành công, mã lỗi nếu chưa init HAL hoặc thiếu RAM tạo task.
 */
OPERATE_RET uart_parser_start(void);

/**
 * @brief Kiểm tra đồng thời 4 điều kiện toàn vẹn của 1 khung 9 byte chiều Main MCU -> ESP32.
 *
 * @param[in] frame Mảng 9 byte ứng viên cần kiểm tra (khác NULL).
 * @return true nếu khung hợp lệ 100%, false nếu sai bất kỳ điều kiện nào.
 */
bool uart_parser_validate_rx_frame(const uint8_t frame[UART_PROTO_FRAME_LEN]);

/**
 * @brief Bơm mảng byte thô vào Ring-Buffer 512 B và chạy giải mã ngay toàn bộ khung 9 byte hoàn chỉnh.
 *
 * Lưu ý đa luồng: Khi task_uart_rx đang chạy, hàm này chỉ được gọi nội bộ từ task_uart_rx.
 * Mở public để phục vụ kiểm thử đơn vị (Unit Test) bơm vector nhiễu/cắt mảnh trực tiếp.
 *
 * @param[in] data Con trỏ mảng byte nhận được (khác NULL).
 * @param[in] len  Số lượng byte bơm vào (> 0).
 * @return Số khung 9 byte hợp lệ đã bắt và điều phối được trong đợt bơm này.
 */
size_t uart_parser_feed_bytes(const uint8_t *data, size_t len);

/**
 * @brief Xóa sạch dữ liệu đang nằm dở trong Ring-Buffer 512 B (giữ nguyên cấu hình).
 */
void uart_parser_reset_ring(void);

/**
 * @brief Đọc bản sao bộ đếm thống kê hoạt động của parser.
 *
 * @param[out] out_stats Con trỏ nhận dữ liệu thống kê (khác NULL).
 * @return OPRT_OK nếu thành công, OPRT_INVALID_PARM nếu out_stats == NULL.
 */
OPERATE_RET uart_parser_get_stats(uart_parser_stats_t *out_stats);

/**
 * @brief Lấy TaskHandle_t của task_uart_rx để task_sys_monitor đo Stack High Watermark.
 */
TaskHandle_t uart_parser_get_task_handle(void);

#ifdef __cplusplus
}
#endif
