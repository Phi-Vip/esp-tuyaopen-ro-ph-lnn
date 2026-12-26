/**
 * @file uart_parser.c
 * @brief Triển khai Ring-Buffer tĩnh 512 B, Parser khung cố định 9 byte và task_uart_rx (Core 1, Prio 12).
 */

#include "uart_proto/uart_parser.h"
#include "hal/hal_uart.h"

#include <string.h>
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_task_wdt.h"
/* Bẫy ESP-IDF 5.4+: xTaskCreatePinnedToCore tách sang idf_additions.h thay vì nằm sẵn trong task.h */
#include "freertos/idf_additions.h"
#include "tal_api.h"

/* Khóa cứng điều kiện kích thước Ring-Buffer là lũy thừa của 2 (>= 9) ngay lúc biên dịch
 * để dùng phép AND bit thay cho phép chia lấy dư (%) trên đường nóng nhận UART. */
_Static_assert((RO_UART_RX_RING_BUF_BYTES >= UART_PROTO_FRAME_LEN) &&
               ((RO_UART_RX_RING_BUF_BYTES & (RO_UART_RX_RING_BUF_BYTES - 1U)) == 0U),
               "RO_UART_RX_RING_BUF_BYTES must be a power of 2 and >= 9");

#define RING_IDX_MASK                   (RO_UART_RX_RING_BUF_BYTES - 1U)

/* Đọc từng mẩu 128 B (< giới hạn 256 B/hàm trên stack Core 1) để bảo vệ ngân sách Stack 4 KB */
#define UART_RX_READ_CHUNK_BYTES        128U

/* Giới hạn số vòng đọc liên tiếp mỗi nhịp (32 * 128 = 4096 B) để nhiễu bão UART không làm đói TWDT */
#define UART_RX_MAX_DRAIN_LOOPS         32U

/* Chu kỳ thức dậy tối đa 1s (< TWDT 10s) để cho ăn Watchdog khi đường truyền nghỉ (không có Heartbeat) */
#define UART_RX_EVT_WAIT_MS             1000U

/* -------------------------------------------------------------------------- */
/* Biến Tĩnh Nội Bộ Trên BSS (Tuyệt đối không dùng malloc/free trên đường nóng) */
/* -------------------------------------------------------------------------- */
static uint8_t             s_rx_ring_buf[RO_UART_RX_RING_BUF_BYTES];
static uint16_t            s_ring_head        = 0U;
static uint16_t            s_ring_tail        = 0U;
static uint16_t            s_ring_count       = 0U;

static uart_parser_cfg_t   s_cfg              = {0};
static uart_parser_stats_t s_stats            = {0};
static TaskHandle_t        s_uart_rx_task_hdl = NULL;
static bool                s_inited           = false;
static bool                s_running          = false;

/* -------------------------------------------------------------------------- */
/* Thao tác Ring-Buffer Tĩnh 512 B (Single-Producer / Single-Consumer)        */
/* -------------------------------------------------------------------------- */

/* Sao chép 9 byte ứng viên kể từ s_ring_tail ra mảng phẳng nhưng CHƯA dịch con trỏ đọc */
static inline void uart_ring_peek_frame(uint8_t out_frame[UART_PROTO_FRAME_LEN])
{
    for (uint16_t i = 0U; i < UART_PROTO_FRAME_LEN; i++) {
        uint16_t idx = (uint16_t)((s_ring_tail + i) & RING_IDX_MASK);
        out_frame[i] = s_rx_ring_buf[idx];
    }
}

/* Dịch con trỏ đọc đi n byte sau khi đã khớp trọn khung (9 byte) hoặc trượt bỏ nhiễu (1 byte) */
static inline void uart_ring_drop(uint16_t n)
{
    if (n >= s_ring_count) {
        s_ring_head  = 0U;
        s_ring_tail  = 0U;
        s_ring_count = 0U;
        return;
    }
    s_ring_tail  = (uint16_t)((s_ring_tail + n) & RING_IDX_MASK);
    s_ring_count = (uint16_t)(s_ring_count - n);
}

/* Ghi tối đa số byte còn trống vào Ring-Buffer và trả về số byte thực tế đã nạp */
static size_t uart_ring_push_available(const uint8_t *data, size_t len)
{
    size_t free_space = (size_t)(RO_UART_RX_RING_BUF_BYTES - s_ring_count);
    size_t to_copy    = (len < free_space) ? len : free_space;

    for (size_t i = 0U; i < to_copy; i++) {
        s_rx_ring_buf[s_ring_head] = data[i];
        s_ring_head = (uint16_t)((s_ring_head + 1U) & RING_IDX_MASK);
    }
    s_ring_count = (uint16_t)(s_ring_count + (uint16_t)to_copy);
    return to_copy;
}

/* -------------------------------------------------------------------------- */
/* Kiểm Tra Toàn Vẹn Khung 9 Byte & Điều Phối Theo Mã Lệnh (3.A.2 & 3.A.3)    */
/* -------------------------------------------------------------------------- */

/* Danh sách đóng đúng 7 mã CMD hợp lệ chiều Main MCU -> ESP32 (chặn nhận nhầm khung giả khi resync) */
static inline bool uart_parser_is_valid_mcu_cmd(uint8_t cmd)
{
    switch (cmd) {
    case UART_CMD_STATUS_GROUP1: /* 0x11 */
    case UART_CMD_TEMP_LEVELS:   /* 0x13 */
    case UART_CMD_TDS_VALUES:    /* 0x14 */
    case UART_CMD_VOL_LEVELS:    /* 0x15 */
    case UART_CMD_FILTER_LIFE:   /* 0x16 */
    case UART_CMD_WATER_TOTAL:   /* 0x17 */
    case UART_CMD_WIFI_RESET:    /* 0x21 */
        return true;
    default:
        return false;
    }
}

bool uart_parser_validate_rx_frame(const uint8_t frame[UART_PROTO_FRAME_LEN])
{
    if (frame == NULL) {
        return false;
    }
    return (frame[UART_IDX_HDR]  == UART_PROTO_HDR_BYTE) &&
           (frame[UART_IDX_DIR]  == UART_PROTO_DIR_MCU_TO_ESP) &&
           uart_parser_is_valid_mcu_cmd(frame[UART_IDX_CMD]) &&
           (frame[UART_IDX_TAIL] == UART_PROTO_TAIL_BYTE) &&
           (frame[UART_IDX_CHK]  == uart_parser_calc_chk(frame));
}

/* Điều phối khung 9 byte đã xác thực sang uart_tx_mgr, task_dp_engine hoặc tuya_net_mgr */
static void uart_parser_dispatch_frame(const uint8_t raw_frame[UART_PROTO_FRAME_LEN])
{
    uint8_t cmd = raw_frame[UART_IDX_CMD];

    /* Bất kỳ khung hợp lệ nào từ Main MCU cũng chứng minh đường dây UART đang sống
     * -> gọi hook để module giám sát (Phase 5) xóa ngay cờ lỗi Bit 8 (mcu_comm_lost) nếu có. */
    if (s_cfg.on_valid_rx_cb != NULL) {
        s_cfg.on_valid_rx_cb(cmd);
    }

    switch (cmd) {
    case UART_CMD_STATUS_GROUP1:
    case UART_CMD_TEMP_LEVELS:
    case UART_CMD_TDS_VALUES:
    case UART_CMD_VOL_LEVELS:
    case UART_CMD_FILTER_LIFE:
    case UART_CMD_WATER_TOTAL: {
        mcu_group_frame_t grp = {0};
        grp.cmd        = cmd;
        grp.payload[0] = raw_frame[UART_IDX_D0];
        grp.payload[1] = raw_frame[UART_IDX_D1];
        grp.payload[2] = raw_frame[UART_IDX_D2];
        grp.payload[3] = raw_frame[UART_IDX_D3];
        memcpy(grp.raw, raw_frame, UART_PROTO_FRAME_LEN);
        grp.rx_tick_ms = (uint32_t)tal_system_get_millisecond();

        /* Báo ACK trước cho uart_tx_mgr để giải phóng lệnh 0x12 đang chờ phản hồi sớm nhất */
        if (s_cfg.on_tx_ack_frame_cb != NULL) {
            s_cfg.on_tx_ack_frame_cb(&grp);
        }

        /* Ranh giới đa luồng Core 1: Dùng timeout = 0 (non-blocking) để task_uart_rx (Prio 12)
         * không bao giờ bị kẹt theo tốc độ xử lý của task_dp_engine (Prio 9). */
        if (s_cfg.dp_group_queue != NULL) {
            if (xQueueSend(s_cfg.dp_group_queue, &grp, 0U) != pdTRUE) {
                s_stats.dp_queue_drops++;
                PR_WARN("[RO_USER | UART_RX] Hang doi dp_group_queue day -> bo khung CMD=0x%02X", (unsigned)cmd);
            }
        }
        break;
    }

    case UART_CMD_WIFI_RESET: {
        uint8_t d0 = raw_frame[UART_IDX_D0];
        if ((d0 != UART_WIFI_RST_MODE_BLE) && (d0 != UART_WIFI_RST_MODE_AP)) {
            s_stats.invalid_payload_drops++;
            PR_WARN("[RO_USER | UART_RX] Bo qua 0x21 do sai che do D0=0x%02X", (unsigned)d0);
            break;
        }

        /* ĐIỂM NGOẶT THỨ TỰ THỜI GIAN THỰC:
         * Bắt buộc xếp hàng gửi ACK 0x22 (D0=0x21) xuống uart_tx_mgr TRƯỚC khi gọi Reset Wi-Fi,
         * giúp task_uart_tx kịp phát hết 9 byte (~0.78 ms) để Main MCU ngừng lặp lệnh 0x21
         * trước khi tiến trình xóa KV hoàn tất và reboot ESP32 vào chế độ Pairing. */
        if (s_cfg.send_wifi_reset_ack_cb != NULL) {
            OPERATE_RET ack_rt = s_cfg.send_wifi_reset_ack_cb();
            if (ack_rt != OPRT_OK) {
                PR_WARN("[RO_USER | UART_RX] Xep hang gui ACK 0x22(D0=0x21) that bai (err=%d)", ack_rt);
            }
        }

        ro_pair_mode_t pair_mode = (d0 == UART_WIFI_RST_MODE_AP)
                                   ? RO_PAIR_MODE_AP_ONLY
                                   : RO_PAIR_MODE_BLE_COMBO;
        PR_NOTICE("[RO_USER | UART_RX] MCU yeu cau Reset Wi-Fi (0x21) -> che do %s",
                  (pair_mode == RO_PAIR_MODE_AP_ONLY) ? "AP_ONLY" : "BLE_COMBO");

        OPERATE_RET rst_rt = (s_cfg.on_wifi_reset_req_cb != NULL)
                             ? s_cfg.on_wifi_reset_req_cb(pair_mode)
                             : tuya_net_mgr_request_reset(pair_mode);
        if (rst_rt != OPRT_OK) {
            PR_ERR("[RO_USER | UART_RX] Goi Reset Wi-Fi that bai (err=%d)", rst_rt);
        }
        break;
    }

    default:
        break;
    }
}

/* Quét Ring-Buffer với thuật toán Resync trượt 1 byte (gọn < 40 dòng C) */
static size_t uart_parser_process_ring(void)
{
    size_t  parsed_cnt = 0U;
    uint8_t candidate[UART_PROTO_FRAME_LEN];

    while (s_ring_count >= UART_PROTO_FRAME_LEN) {
        if (s_rx_ring_buf[s_ring_tail] != UART_PROTO_HDR_BYTE) {
            uart_ring_drop(1U);
            s_stats.resync_drop_bytes++;
            continue;
        }

        uart_ring_peek_frame(candidate);

        /* Khúc cua Resync 4 điều kiện:
         * Chỉ rút trọn 9 byte khi khớp đồng thời DIR=0x01, CMD hợp lệ, Tail=0xAF và Checksum.
         * Nếu sai bất kỳ điều kiện nào, CHỈ TRƯỢT BỎ 1 BYTE (0xA0 giả) để bảo toàn tuyệt đối
         * khung 9 byte thật có thể nằm gối lên bên trong 8 byte còn lại. */
        if ((candidate[UART_IDX_DIR] == UART_PROTO_DIR_MCU_TO_ESP) &&
            uart_parser_is_valid_mcu_cmd(candidate[UART_IDX_CMD]) &&
            (candidate[UART_IDX_TAIL] == UART_PROTO_TAIL_BYTE)) {
            if (candidate[UART_IDX_CHK] == uart_parser_calc_chk(candidate)) {
                uart_ring_drop(UART_PROTO_FRAME_LEN);
                s_stats.valid_frames++;
                parsed_cnt++;
                uart_parser_dispatch_frame(candidate);
                continue;
            }
            s_stats.checksum_errors++;
        }

        uart_ring_drop(1U);
        s_stats.resync_drop_bytes++;
    }

    return parsed_cnt;
}

/* -------------------------------------------------------------------------- */
/* Luồng Đọc Sự Kiện UART2 Non-Blocking Trên Core 1 (task_uart_rx, Prio 12)   */
/* -------------------------------------------------------------------------- */

/* Rút cạn dữ liệu đang chờ trong bộ đệm phần cứng hal_uart theo từng mẩu 128 byte */
static void uart_parser_drain_hw_rx(void)
{
    uint8_t rx_chunk[UART_RX_READ_CHUNK_BYTES];

    for (uint32_t loop = 0U; loop < UART_RX_MAX_DRAIN_LOOPS; loop++) {
        int read_len = hal_uart_read(rx_chunk, sizeof(rx_chunk), 0U);
        if (read_len <= 0) {
            break;
        }
        (void)uart_parser_feed_bytes(rx_chunk, (size_t)read_len);
    }
}

/* Xả bỏ dữ liệu gãy khúc khi xảy ra sự cố tràn HW FIFO / Driver Buffer của ESP-IDF */
static void uart_parser_recover_hw_overflow(QueueHandle_t evt_queue)
{
    uint8_t discard_buf[UART_RX_READ_CHUNK_BYTES];

    for (uint32_t loop = 0U; loop < UART_RX_MAX_DRAIN_LOOPS; loop++) {
        if (hal_uart_read(discard_buf, sizeof(discard_buf), 0U) <= 0) {
            break;
        }
    }

    /* Dòng byte đã bị đứt đoạn do tràn FIFO -> xóa Ring-Buffer và reset Event Queue
     * để ISR của ESP-IDF không bị kẹt ngừng đẩy sự kiện UART_DATA mới. */
    uart_parser_reset_ring();
    if (evt_queue != NULL) {
        (void)xQueueReset(evt_queue);
    }
}

static void task_uart_rx(void *arg)
{
    (void)arg;

    QueueHandle_t evt_queue = hal_uart_get_event_queue();
    if (evt_queue == NULL) {
        PR_ERR("[RO_USER | UART_RX] Hang doi hal_uart rong (NULL) -> dung task_uart_rx!");
        s_running          = false;
        s_uart_rx_task_hdl = NULL;
        vTaskDelete(NULL);
        return;
    }

    if (esp_task_wdt_add(NULL) != ESP_OK) {
        PR_WARN("[RO_USER | UART_RX] Khong dang ky duoc task_uart_rx vao TWDT");
    }

    PR_NOTICE("[RO_USER | UART_RX] Khoi chay task_uart_rx tren Core %d (prio=%u, ring=%u B)",
              (int)xPortGetCoreID(),
              (unsigned)uxTaskPriorityGet(NULL),
              (unsigned)RO_UART_RX_RING_BUF_BYTES);

    uart_event_t evt;
    for (;;) {
        BaseType_t got_evt = xQueueReceive(evt_queue, &evt, pdMS_TO_TICKS(UART_RX_EVT_WAIT_MS));
        (void)esp_task_wdt_reset();

        if (got_evt != pdTRUE) {
            /* Hết 1s đường truyền nghỉ: quét vét dự phòng trường hợp Queue sự kiện ISR từng đầy */
            uart_parser_drain_hw_rx();
            continue;
        }

        switch (evt.type) {
        case UART_DATA:
            uart_parser_drain_hw_rx();
            break;

        case UART_FIFO_OVF:
        case UART_BUFFER_FULL:
            s_stats.hw_fifo_overflows++;
            PR_WARN("[RO_USER | UART_RX] Tran bo dem UART2 (evt=%d) -> xoa & dong bo lai", (int)evt.type);
            uart_parser_recover_hw_overflow(evt_queue);
            break;

        case UART_BREAK:
        case UART_PARITY_ERR:
        case UART_FRAME_ERR:
            /* Nhiễu xung EMI (đóng cắt thanh nhiệt/bơm): vẫn rút byte ra để bộ trượt 1 byte tự lọc */
            PR_DEBUG("[RO_USER | UART_RX] Phat hien nhieu duong day UART2 (evt=%d)", (int)evt.type);
            uart_parser_drain_hw_rx();
            break;

        default:
            break;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Triển Khai Các Hàm API Public                                              */
/* -------------------------------------------------------------------------- */

OPERATE_RET uart_parser_init(const uart_parser_cfg_t *cfg)
{
    uart_parser_reset_ring();
    memset(&s_stats, 0, sizeof(s_stats));

    if (cfg != NULL) {
        s_cfg = *cfg;
    } else {
        memset(&s_cfg, 0, sizeof(s_cfg));
    }

    s_inited = true;
    return OPRT_OK;
}

OPERATE_RET uart_parser_start(void)
{
    if (!s_inited) {
        PR_ERR("[RO_USER | UART_RX] Phai goi uart_parser_init() truoc khi start");
        return OPRT_COM_ERROR;
    }
    if (s_running) {
        return OPRT_OK;
    }
    if (hal_uart_get_event_queue() == NULL) {
        PR_ERR("[RO_USER | UART_RX] hal_uart_init() chua san sang (event queue NULL)");
        return OPRT_COM_ERROR;
    }

    BaseType_t xret = xTaskCreatePinnedToCore(task_uart_rx,
                                              "task_uart_rx",
                                              RO_TASK_UART_RX_STACK_BYTES,
                                              NULL,
                                              RO_TASK_UART_RX_PRIO,
                                              &s_uart_rx_task_hdl,
                                              RO_CORE_APP);
    if (xret != pdPASS) {
        PR_ERR("[RO_USER | UART_RX] Tao task_uart_rx tren Core %d that bai!", RO_CORE_APP);
        s_uart_rx_task_hdl = NULL;
        return OPRT_COM_ERROR;
    }

    s_running = true;
    return OPRT_OK;
}

size_t uart_parser_feed_bytes(const uint8_t *data, size_t len)
{
    if ((data == NULL) || (len == 0U)) {
        return 0U;
    }

    size_t total_parsed = 0U;
    size_t offset       = 0U;

    /* Nạp từng chặng vừa khít khoảng trống Ring-Buffer và rút khung ngay sau mỗi chặng.
     * Nhờ uart_parser_process_ring() luôn rút s_ring_count xuống <= 8 byte,
     * vòng lặp này xử lý mượt mọi burst > 512 byte mà không bao giờ làm rớt khung hợp lệ. */
    while (offset < len) {
        size_t pushed = uart_ring_push_available(&data[offset], len - offset);
        if (pushed == 0U) {
            /* Chốt chặn phòng thủ không bao giờ kẹt vòng lặp nếu buffer vẫn đầy */
            uart_ring_drop(1U);
            s_stats.hw_fifo_overflows++;
            continue;
        }
        offset += pushed;
        total_parsed += uart_parser_process_ring();
    }

    return total_parsed;
}

void uart_parser_reset_ring(void)
{
    s_ring_head  = 0U;
    s_ring_tail  = 0U;
    s_ring_count = 0U;
}

OPERATE_RET uart_parser_get_stats(uart_parser_stats_t *out_stats)
{
    if (out_stats == NULL) {
        return OPRT_INVALID_PARM;
    }
    *out_stats = s_stats;
    return OPRT_OK;
}

TaskHandle_t uart_parser_get_task_handle(void)
{
    return s_uart_rx_task_hdl;
}
