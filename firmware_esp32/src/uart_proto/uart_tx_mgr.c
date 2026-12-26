/**
 * @file uart_tx_mgr.c
 * @brief Triển khai hàng đợi truyền UART 9 byte, khớp ACK ngữ nghĩa, Retry 3x và đồng bộ 0x22 (Core 1, Prio 11).
 */

#include "uart_proto/uart_tx_mgr.h"
#include "hal/hal_uart.h"

#include <string.h>
#include "esp_err.h"
#include "esp_task_wdt.h"
/* Bẫy ESP-IDF 5.4+: xTaskCreatePinnedToCore tách riêng sang idf_additions.h */
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "tal_api.h"

/* Quy đổi giới hạn lưu lượng sang đơn vị byte trên khung UART (mL / 10 -> 15..100, bước 5) */
#define UART_VOL_SCALED_MIN                 (RO_VOLUME_LEVEL_MIN / RO_VOLUME_UART_SCALE)
#define UART_VOL_SCALED_MAX                 (RO_VOLUME_LEVEL_MAX / RO_VOLUME_UART_SCALE)
#define UART_VOL_SCALED_STEP                (RO_VOLUME_LEVEL_STEP / RO_VOLUME_UART_SCALE)

/* Mặt nạ đủ 6 nhóm trạng thái (Bit 0..5 tương ứng 0x11, 0x13, 0x14, 0x15, 0x16, 0x17) */
#define UART_ALL_6_GROUPS_MASK              0x3FU

/* Khoảng gia hạn chờ khung kế tiếp (250 ms > khuyến nghị 50–100 ms của MCU) khi đang nhận dở 6 nhóm 0x22 */
#define UART_QUERY_INTER_FRAME_TIMEOUT_MS   250U

/* Chu kỳ thức dậy tối đa khi hàng đợi rỗng (1s < TWDT 10s); tuyệt đối KHÔNG phát gói Heartbeat */
#define UART_TX_IDLE_WAIT_MS                1000U

typedef struct {
    uint8_t cmd;        /* UART_CMD_CONTROL (0x12) hoặc UART_CMD_QUERY_OR_ACK (0x22) */
    uint8_t d0;         /* Sub-CMD                                                   */
    uint8_t d1;         /* Payload D1                                                */
    uint8_t d2;         /* Payload D2                                                */
    uint8_t d3;         /* Payload D3 (dự phòng = 0x00)                              */
    bool    wait_ack;   /* true = chờ phản hồi 500 ms + Retry x3; false = bắn xong đi tiếp */
} uart_tx_item_t;

typedef enum {
    UART_ACK_NOT_RELEVANT = 0,      /* Khung thuộc nhóm khác (VD nhận 0x14 TDS khi đang chờ 0x11) */
    UART_ACK_GROUP_SEEN_UNMATCHED,  /* Đúng nhóm nhưng chưa khớp giá trị & không có cờ lỗi Safety */
    UART_ACK_MATCHED_TARGET,        /* Giá trị thực tế từ Main MCU đã khớp đúng đích yêu cầu      */
    UART_ACK_SAFETY_OVERRIDE        /* Main MCU từ chối hợp lệ do đang vướng cờ lỗi an toàn       */
} uart_ack_match_t;

/* -------------------------------------------------------------------------- */
/* Trạng Thái Tĩnh Nội Bộ Trên BSS                                            */
/* -------------------------------------------------------------------------- */
static QueueHandle_t    s_tx_cmd_queue      = NULL;
static QueueHandle_t    s_ack_frame_queue   = NULL;
static TaskHandle_t     s_uart_tx_task_hdl  = NULL;

static uart_tx_cfg_t    s_cfg               = {0};
static uart_tx_stats_t  s_stats             = {0};

static volatile bool    s_waiting_ack       = false;
static volatile bool    s_query_all_pending = false;
static bool             s_was_cloud_online  = false;
static bool             s_inited            = false;
static bool             s_running           = false;

/* -------------------------------------------------------------------------- */
/* Hàm Nội Bộ Kiểm Tra Biên, Gửi Khung & Đối Chiếu Ngữ Nghĩa Phản Hồi         */
/* -------------------------------------------------------------------------- */

static uint32_t uart_tx_now_ms(void)
{
    return (uint32_t)tal_system_get_millisecond();
}

static bool uart_tx_validate_ctrl_params(uart_ctrl_subcmd_t sub_cmd, uint8_t d1, uint8_t d2)
{
    switch (sub_cmd) {
    case UART_CTRL_SWITCH_HOT:
    case UART_CTRL_SWITCH_COLD:
    case UART_CTRL_CHILD_LOCK:
    case UART_CTRL_WASH:
        return (d1 <= 1U) && (d2 == 0U);

    case UART_CTRL_TEMP_LEVEL:
        return (d1 >= 1U) && (d1 <= 4U) &&
               (d2 >= RO_TEMP_LEVEL_MIN) && (d2 <= RO_TEMP_LEVEL_MAX) &&
               ((d2 % RO_TEMP_LEVEL_STEP) == 0U);

    case UART_CTRL_PH_POWER_LEVEL:
        return (d1 >= RO_PH_LEVEL_MIN) && (d1 <= RO_PH_LEVEL_MAX) && (d2 == 0U);

    case UART_CTRL_RESET_FILTER:
        return (d1 >= 1U) && (d1 <= 4U) && (d2 == 0U);

    case UART_CTRL_VOL_LEVEL:
        return (d1 >= 1U) && (d1 <= 4U) &&
               (d2 >= UART_VOL_SCALED_MIN) && (d2 <= UART_VOL_SCALED_MAX) &&
               ((d2 % UART_VOL_SCALED_STEP) == 0U);

    default:
        return false;
    }
}

/* Ánh xạ mã nhóm trạng thái (0x11, 0x13..0x17) sang bit 0..5 phục vụ kiểm đếm đủ 6 nhóm của lệnh 0x22 */
static uint8_t uart_tx_group_cmd_to_bit(uint8_t group_cmd)
{
    switch (group_cmd) {
    case UART_CMD_STATUS_GROUP1: return (1U << 0);
    case UART_CMD_TEMP_LEVELS:   return (1U << 1);
    case UART_CMD_TDS_VALUES:    return (1U << 2);
    case UART_CMD_VOL_LEVELS:    return (1U << 3);
    case UART_CMD_FILTER_LIFE:   return (1U << 4);
    case UART_CMD_WATER_TOTAL:   return (1U << 5);
    default:                     return 0U;
    }
}

/* Đánh giá ngữ nghĩa khung phản hồi từ Main MCU cho lệnh điều khiển 0x12 (Mục 3.B.2) */
static uart_ack_match_t uart_tx_evaluate_ctrl_ack(const uart_tx_item_t *req,
                                                  const mcu_group_frame_t *rx)
{
    uint8_t sub = req->d0;

    switch ((uart_ctrl_subcmd_t)sub) {
    case UART_CTRL_SWITCH_HOT:
    case UART_CTRL_SWITCH_COLD:
    case UART_CTRL_CHILD_LOCK:
    case UART_CTRL_WASH: {
        if (rx->cmd != UART_CMD_STATUS_GROUP1) {
            return UART_ACK_NOT_RELEVANT;
        }
        uint8_t flag_mask = 0U;
        if (sub == UART_CTRL_SWITCH_HOT)       { flag_mask = UART_FLAG_SWITCH_HOT;  }
        else if (sub == UART_CTRL_SWITCH_COLD) { flag_mask = UART_FLAG_SWITCH_COLD; }
        else if (sub == UART_CTRL_CHILD_LOCK)  { flag_mask = UART_FLAG_CHILD_LOCK;  }
        else                                   { flag_mask = UART_FLAG_WASH;        }

        bool actual_on = ((rx->payload[0] & flag_mask) != 0U);
        bool target_on = (req->d1 != 0U);
        if (actual_on == target_on) {
            return UART_ACK_MATCHED_TARGET;
        }

        /* KHÚC CUA SAFETY OVERRIDE:
         * Nếu yêu cầu bật nóng (D0=0x01, D1=1) nhưng Main MCU giữ OFF kèm cờ lỗi E0..E5
         * (hoặc bất kỳ cờ fault phần cứng nào != 0 khi từ chối lệnh công tắc), phải chốt ACK ngay
         * ở khung đầu tiên để App hoàn tác nút về OFF < 1s mà KHÔNG Retry vô ích hay báo mất UART. */
        uint16_t fault = (uint16_t)(((uint16_t)rx->payload[2] << 8) | rx->payload[3]);
        if ((sub == UART_CTRL_SWITCH_HOT) && target_on && ((fault & UART_HEATING_BLOCK_FAULT_MASK) != 0U)) {
            return UART_ACK_SAFETY_OVERRIDE;
        }
        if (fault != 0U) {
            return UART_ACK_SAFETY_OVERRIDE;
        }
        return UART_ACK_GROUP_SEEN_UNMATCHED;
    }

    case UART_CTRL_PH_POWER_LEVEL: {
        if (rx->cmd != UART_CMD_STATUS_GROUP1) {
            return UART_ACK_NOT_RELEVANT;
        }
        if (rx->payload[1] == req->d1) {
            return UART_ACK_MATCHED_TARGET;
        }
        uint16_t fault = (uint16_t)(((uint16_t)rx->payload[2] << 8) | rx->payload[3]);
        if (fault != 0U) {
            return UART_ACK_SAFETY_OVERRIDE;
        }
        return UART_ACK_GROUP_SEEN_UNMATCHED;
    }

    case UART_CTRL_TEMP_LEVEL:
        if (rx->cmd != UART_CMD_TEMP_LEVELS) {
            return UART_ACK_NOT_RELEVANT;
        }
        if ((req->d1 >= 1U) && (req->d1 <= 4U) && (rx->payload[req->d1 - 1U] == req->d2)) {
            return UART_ACK_MATCHED_TARGET;
        }
        return UART_ACK_GROUP_SEEN_UNMATCHED;

    case UART_CTRL_RESET_FILTER:
        if (rx->cmd != UART_CMD_FILTER_LIFE) {
            return UART_ACK_NOT_RELEVANT;
        }
        /* Sau lệnh reset lõi 1..4, Main MCU xác nhận bằng khung 0x16 với tuổi thọ lõi đó = 100% */
        if ((req->d1 >= 1U) && (req->d1 <= 4U) && (rx->payload[req->d1 - 1U] == RO_FILTER_LIFE_MAX)) {
            return UART_ACK_MATCHED_TARGET;
        }
        return UART_ACK_GROUP_SEEN_UNMATCHED;

    case UART_CTRL_VOL_LEVEL:
        if (rx->cmd != UART_CMD_VOL_LEVELS) {
            return UART_ACK_NOT_RELEVANT;
        }
        if ((req->d1 >= 1U) && (req->d1 <= 4U) && (rx->payload[req->d1 - 1U] == req->d2)) {
            return UART_ACK_MATCHED_TARGET;
        }
        return UART_ACK_GROUP_SEEN_UNMATCHED;

    default:
        return UART_ACK_NOT_RELEVANT;
    }
}

static bool uart_tx_write_wire(const uint8_t frame[UART_PROTO_FRAME_LEN])
{
    uart_tx_raw_write_fn_t write_fn = (s_cfg.raw_write_fn != NULL)
                                      ? s_cfg.raw_write_fn
                                      : hal_uart_write;
    int written = write_fn(frame, UART_PROTO_FRAME_LEN);
    if (written != (int)UART_PROTO_FRAME_LEN) {
        PR_ERR("[RO_USER | UART_TX] Loi ghi UART2 (da_ghi=%d, can=%u B)",
               written, (unsigned)UART_PROTO_FRAME_LEN);
        return false;
    }
    s_stats.frames_sent++;
    return true;
}

static void uart_tx_notify_failure(const uart_tx_item_t *item, uint8_t retries_done, bool mcu_silent)
{
    s_stats.fail_fast_aborts++;

    uart_tx_fail_info_t info = {
        .cmd               = item->cmd,
        .d0                = item->d0,
        .d1                = item->d1,
        .d2                = item->d2,
        .retries_attempted = retries_done,
        .mcu_silent        = mcu_silent,
    };

    PR_ERR("[RO_USER | UART_TX] HUY LENH (Fail-Fast) CMD=0x%02X D0=0x%02X D1=%u D2=%u sau %u lan thu lai (MCU_im_lang=%d)",
           (unsigned)info.cmd, (unsigned)info.d0, (unsigned)info.d1, (unsigned)info.d2,
           (unsigned)retries_done, mcu_silent ? 1 : 0);

    /* 1. Với lệnh điều khiển 0x12: bắt buộc báo dp_engine hoàn tác Shadow hiện có về App
     *    để nút bấm trên giao diện Smart Life không bị kẹt ở trạng thái giả. */
    if ((item->cmd == UART_CMD_CONTROL) && (s_cfg.on_ctrl_fail_rollback_cb != NULL)) {
        s_cfg.on_ctrl_fail_rollback_cb(&info);
    }

    /* 2. Chỉ khi Main MCU hoàn toàn im lặng (không nhận được nhóm đích nào suốt 1+3 lần phát)
     *    mới kích hoạt hook báo mất giao tiếp UART (để Phase 5 tự tổng hợp bật Bit 8). */
    if (mcu_silent && (s_cfg.on_comm_lost_cb != NULL)) {
        s_cfg.on_comm_lost_cb(&info);
    }
}

/* Thực thi chu trình phát 1 lần đầu + tối đa 3 lần Retry (mỗi lần chờ 500 ms) */
static void uart_tx_execute_with_retry(const uart_tx_item_t *item,
                                       const uint8_t frame[UART_PROTO_FRAME_LEN])
{
    bool    saw_expected_group = false;
    uint8_t rx_groups_mask     = 0U;

    /* BẪY ĐA LUỒNG CORE 1 (task_uart_rx Prio 12 > task_uart_tx Prio 11):
     * Phải xóa sạch s_ack_frame_queue và bật cờ s_waiting_ack = true TRƯỚC khi gọi write_wire().
     * Nếu bật cờ sau khi phát, Main MCU phản hồi nhanh (~1.5 ms) sẽ đánh thức task_uart_rx (Prio 12)
     * chiếm quyền CPU ngay lập tức và bỏ lỡ gói ACK trước khi task_uart_tx kịp vào trạng thái chờ. */
    (void)xQueueReset(s_ack_frame_queue);
    s_waiting_ack = true;

    uint8_t retries_done = 0U;
    for (uint8_t attempt = 0U; attempt <= RO_UART_TX_MAX_RETRIES; attempt++) {
        if (attempt > 0U) {
            retries_done = attempt;
            s_stats.retries_sent++;
            PR_WARN("[RO_USER | UART_TX] Thu lai lan %u/%u (qua han 500ms) cho CMD=0x%02X D0=0x%02X",
                    (unsigned)attempt, (unsigned)RO_UART_TX_MAX_RETRIES,
                    (unsigned)item->cmd, (unsigned)item->d0);
        }

        (void)uart_tx_write_wire(frame);

        uint32_t window_start_ms  = uart_tx_now_ms();
        uint32_t window_budget_ms = RO_UART_ACK_TIMEOUT_MS;

        for (;;) {
            /* Dùng phép trừ số nguyên không dấu (now - start) để miễn nhiễm tràn bộ đếm 32-bit sau 49.7 ngày */
            uint32_t elapsed_ms = uart_tx_now_ms() - window_start_ms;
            if (elapsed_ms >= window_budget_ms) {
                break;
            }

            uint32_t         remain_ms = window_budget_ms - elapsed_ms;
            TickType_t       wait_tks  = pdMS_TO_TICKS(remain_ms);
            mcu_group_frame_t rx_grp   = {0};

            if (xQueueReceive(s_ack_frame_queue, &rx_grp, (wait_tks > 0U) ? wait_tks : 1U) != pdTRUE) {
                break;
            }

            if (item->cmd == UART_CMD_CONTROL) {
                uart_ack_match_t res = uart_tx_evaluate_ctrl_ack(item, &rx_grp);
                if (res == UART_ACK_MATCHED_TARGET) {
                    s_waiting_ack = false;
                    s_stats.ctrl_acked++;
                    return;
                }
                if (res == UART_ACK_SAFETY_OVERRIDE) {
                    s_waiting_ack = false;
                    s_stats.safety_overrides++;
                    PR_NOTICE("[RO_USER | UART_TX] MCU TU CHOI (Safety Override) lenh 0x12(D0=0x%02X), ma_loi=0x%02X%02X",
                              (unsigned)item->d0, (unsigned)rx_grp.payload[2], (unsigned)rx_grp.payload[3]);
                    return;
                }
                if (res == UART_ACK_GROUP_SEEN_UNMATCHED) {
                    saw_expected_group = true;
                }
            } else if ((item->cmd == UART_CMD_QUERY_OR_ACK) && (item->d0 == UART_QUERY_SUB_ALL_GROUPS)) {
                uint8_t bit = uart_tx_group_cmd_to_bit(rx_grp.cmd);
                if (bit != 0U) {
                    saw_expected_group = true;
                    if ((rx_groups_mask & bit) == 0U) {
                        rx_groups_mask |= bit;
                        if (rx_groups_mask == UART_ALL_6_GROUPS_MASK) {
                            s_waiting_ack = false;
                            s_stats.query_all_completed++;
                            PR_INFO("[RO_USER | UART_TX] Da nhan du 6 nhom trang thai cho lenh 0x22");
                            return;
                        }
                        /* Main MCU thật giãn cách 6 khung 50–100 ms/khung (tổng ~600 ms):
                         * Mỗi khi nhận thêm 1 nhóm mới, gia hạn cửa sổ thêm 250 ms cho khung kế tiếp. */
                        window_start_ms  = uart_tx_now_ms();
                        window_budget_ms = UART_QUERY_INTER_FRAME_TIMEOUT_MS;
                    }
                }
            }
        }

#if defined(ESP_PLATFORM) || defined(TUYAOPEN_PLATFORM_ESP32)
        if (xTaskGetCurrentTaskHandle() == s_uart_tx_task_hdl) {
            (void)esp_task_wdt_reset();
        }
#endif
    }

    s_waiting_ack = false;
    uart_tx_notify_failure(item, retries_done, !saw_expected_group);
}

/* -------------------------------------------------------------------------- */
/* Vòng Lặp Task Phát Trên Core 1 (task_uart_tx, Priority 11, Stack 3 KB)     */
/* -------------------------------------------------------------------------- */

bool uart_tx_step_once(uint32_t wait_queue_ms)
{
    if (!s_inited || (s_tx_cmd_queue == NULL)) {
        return false;
    }

    TickType_t     ticks = (wait_queue_ms == 0U) ? 0U : pdMS_TO_TICKS(wait_queue_ms);
    uart_tx_item_t item  = {0};

    if (xQueueReceive(s_tx_cmd_queue, &item, ticks) != pdTRUE) {
        return false;
    }

    if ((item.cmd == UART_CMD_QUERY_OR_ACK) && (item.d0 == UART_QUERY_SUB_ALL_GROUPS)) {
        s_query_all_pending = false;
    }

    uint8_t frame[UART_PROTO_FRAME_LEN];
    if (uart_tx_build_frame(item.cmd, item.d0, item.d1, item.d2, item.d3, frame) != OPRT_OK) {
        return true;
    }

    if (!item.wait_ack) {
        /* Gói ACK 0x22 (D0=0x21): Phát thẳng 1 lần không chờ phản hồi */
        (void)uart_tx_write_wire(frame);
        return true;
    }

    uart_tx_execute_with_retry(&item, frame);
    return true;
}

static void task_uart_tx(void *arg)
{
    (void)arg;

    if (esp_task_wdt_add(NULL) != ESP_OK) {
        PR_WARN("[RO_USER | UART_TX] Khong dang ky duoc task_uart_tx vao TWDT");
    }

    PR_NOTICE("[RO_USER | UART_TX] Khoi chay task_uart_tx tren Core %d (prio=%u, tat Heartbeat)",
              (int)xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    for (;;) {
        (void)uart_tx_step_once(UART_TX_IDLE_WAIT_MS);
        (void)esp_task_wdt_reset();
    }
}

/* -------------------------------------------------------------------------- */
/* Triển Khai Các Hàm API Public                                              */
/* -------------------------------------------------------------------------- */

OPERATE_RET uart_tx_init(const uart_tx_cfg_t *cfg)
{
    if (!s_inited) {
        s_tx_cmd_queue = xQueueCreate(UART_TX_CMD_QUEUE_LEN, sizeof(uart_tx_item_t));
        if (s_tx_cmd_queue == NULL) {
            PR_ERR("[RO_USER | UART_TX] Tao hang doi s_tx_cmd_queue that bai!");
            return OPRT_COM_ERROR;
        }

        /* Vùng dọn dẹp lỗi (Rollback): Giải phóng s_tx_cmd_queue nếu tạo Queue thứ 2 thất bại */
        s_ack_frame_queue = xQueueCreate(UART_TX_ACK_QUEUE_LEN, sizeof(mcu_group_frame_t));
        if (s_ack_frame_queue == NULL) {
            PR_ERR("[RO_USER | UART_TX] Tao hang doi s_ack_frame_queue that bai!");
            vQueueDelete(s_tx_cmd_queue);
            s_tx_cmd_queue = NULL;
            return OPRT_COM_ERROR;
        }
        s_inited = true;
    } else {
        (void)xQueueReset(s_tx_cmd_queue);
        (void)xQueueReset(s_ack_frame_queue);
    }

    memset(&s_stats, 0, sizeof(s_stats));
    s_waiting_ack       = false;
    s_query_all_pending = false;
    s_was_cloud_online  = false;

    if (cfg != NULL) {
        s_cfg = *cfg;
    } else {
        memset(&s_cfg, 0, sizeof(s_cfg));
    }

    return OPRT_OK;
}

OPERATE_RET uart_tx_start(void)
{
    if (!s_inited) {
        PR_ERR("[RO_USER | UART_TX] Phai goi uart_tx_init() truoc khi start");
        return OPRT_COM_ERROR;
    }
    if (s_running) {
        return OPRT_OK;
    }

    BaseType_t xret = xTaskCreatePinnedToCore(task_uart_tx,
                                              "task_uart_tx",
                                              RO_TASK_UART_TX_STACK_BYTES,
                                              NULL,
                                              RO_TASK_UART_TX_PRIO,
                                              &s_uart_tx_task_hdl,
                                              RO_CORE_APP);
    if (xret != pdPASS) {
        PR_ERR("[RO_USER | UART_TX] Tao task_uart_tx tren Core %d that bai!", RO_CORE_APP);
        s_uart_tx_task_hdl = NULL;
        return OPRT_COM_ERROR;
    }

    s_running = true;
    return OPRT_OK;
}

OPERATE_RET uart_tx_build_frame(uint8_t cmd,
                                uint8_t d0,
                                uint8_t d1,
                                uint8_t d2,
                                uint8_t d3,
                                uint8_t out_frame[UART_PROTO_FRAME_LEN])
{
    if (out_frame == NULL) {
        return OPRT_INVALID_PARM;
    }
    if ((cmd != UART_CMD_CONTROL) && (cmd != UART_CMD_QUERY_OR_ACK)) {
        return OPRT_INVALID_PARM;
    }

    out_frame[UART_IDX_HDR]  = UART_PROTO_HDR_BYTE;
    out_frame[UART_IDX_DIR]  = UART_PROTO_DIR_ESP_TO_MCU;
    out_frame[UART_IDX_CMD]  = cmd;
    out_frame[UART_IDX_D0]   = d0;
    out_frame[UART_IDX_D1]   = d1;
    out_frame[UART_IDX_D2]   = d2;
    out_frame[UART_IDX_D3]   = d3;
    out_frame[UART_IDX_CHK]  = uart_parser_calc_chk(out_frame);
    out_frame[UART_IDX_TAIL] = UART_PROTO_TAIL_BYTE;
    return OPRT_OK;
}

OPERATE_RET uart_tx_enqueue_ctrl(uart_ctrl_subcmd_t sub_cmd, uint8_t d1, uint8_t d2)
{
    if (!s_inited || (s_tx_cmd_queue == NULL)) {
        return OPRT_COM_ERROR;
    }
    if (!uart_tx_validate_ctrl_params(sub_cmd, d1, d2)) {
        PR_WARN("[RO_USER | UART_TX] Tu choi tham so 0x12 sai bien: D0=0x%02X D1=%u D2=%u",
                (unsigned)sub_cmd, (unsigned)d1, (unsigned)d2);
        return OPRT_INVALID_PARM;
    }

    uart_tx_item_t item = {
        .cmd      = UART_CMD_CONTROL,
        .d0       = (uint8_t)sub_cmd,
        .d1       = d1,
        .d2       = d2,
        .d3       = 0U,
        .wait_ack = true,
    };

    if (xQueueSendToBack(s_tx_cmd_queue, &item, 0U) != pdTRUE) {
        s_stats.tx_queue_drops++;
        PR_WARN("[RO_USER | UART_TX] Hang doi TX day -> bo qua lenh 0x12(D0=0x%02X)", (unsigned)sub_cmd);
        return OPRT_COM_ERROR;
    }
    return OPRT_OK;
}

OPERATE_RET uart_tx_enqueue_query_all(void)
{
    if (!s_inited || (s_tx_cmd_queue == NULL)) {
        return OPRT_COM_ERROR;
    }
    /* Chống xếp chồng nhiều lệnh 0x22 trùng lặp khi mạng chập chờn đóng/mở liên tiếp */
    if (s_query_all_pending) {
        return OPRT_OK;
    }

    uart_tx_item_t item = {
        .cmd      = UART_CMD_QUERY_OR_ACK,
        .d0       = (uint8_t)UART_QUERY_SUB_ALL_GROUPS,
        .d1       = 0U,
        .d2       = 0U,
        .d3       = 0U,
        .wait_ack = true,
    };

    s_query_all_pending = true;
    if (xQueueSendToBack(s_tx_cmd_queue, &item, 0U) != pdTRUE) {
        s_query_all_pending = false;
        s_stats.tx_queue_drops++;
        PR_WARN("[RO_USER | UART_TX] Hang doi TX day -> bo qua 0x22(HOI 6 NHOM)");
        return OPRT_COM_ERROR;
    }
    return OPRT_OK;
}

OPERATE_RET uart_tx_enqueue_wifi_reset_ack(void)
{
    if (!s_inited || (s_tx_cmd_queue == NULL)) {
        return OPRT_COM_ERROR;
    }

    uart_tx_item_t item = {
        .cmd      = UART_CMD_QUERY_OR_ACK,
        .d0       = (uint8_t)UART_QUERY_SUB_ACK_WIFI_RST,
        .d1       = 0U,
        .d2       = 0U,
        .d3       = 0U,
        .wait_ack = false,
    };

    /* Chèn thẳng lên ĐẦU hàng đợi (SendToFront) để phát ngay lập tức trước khi ESP32 reboot */
    if (xQueueSendToFront(s_tx_cmd_queue, &item, 0U) != pdTRUE) {
        s_stats.tx_queue_drops++;
        PR_WARN("[RO_USER | UART_TX] Hang doi TX day -> bo qua 0x22(ACK_RESET_WIFI)");
        return OPRT_COM_ERROR;
    }
    return OPRT_OK;
}

void uart_tx_on_rx_group_frame(const mcu_group_frame_t *frame)
{
    if (!s_inited || !s_waiting_ack || (frame == NULL) || (s_ack_frame_queue == NULL)) {
        return;
    }
    /* Non-blocking (0 tick) để không bao giờ giữ chân task_uart_rx (Prio 12) */
    (void)xQueueSendToBack(s_ack_frame_queue, frame, 0U);
}

/* CẢNH BÁO NGỮ CẢNH CORE 0:
 * Hàm này được gọi trực tiếp từ callback sự kiện mạng của tuya_net_mgr (Core 0).
 * Chỉ kiểm tra sườn lên CLOUD_ONLINE và đẩy gói vào Queue với timeout = 0 (tuyệt đối không chờ ACK tại đây). */
void uart_tx_on_net_state_change(ro_net_state_t new_state)
{
    if (!s_inited) {
        return;
    }

    if (new_state == RO_NET_STATE_CLOUD_ONLINE) {
        if (!s_was_cloud_online) {
            s_was_cloud_online = true;
            PR_NOTICE("[RO_USER | UART_TX] Cloud da Online -> xep hang gui 0x22(D0=0x00) dong bo 6 nhom");
            (void)uart_tx_enqueue_query_all();
        }
    } else {
        s_was_cloud_online = false;
    }
}

OPERATE_RET uart_tx_get_stats(uart_tx_stats_t *out_stats)
{
    if (out_stats == NULL) {
        return OPRT_INVALID_PARM;
    }
    *out_stats = s_stats;
    return OPRT_OK;
}

TaskHandle_t uart_tx_get_task_handle(void)
{
    return s_uart_tx_task_hdl;
}
