#pragma once

/**
 * @file dp_confirm.h
 * @brief Quản lý Confirm-State (cờ chờ xác nhận từ Main MCU) và bản sao trạng thái xác nhận (Phase 3 - Mục 3.C.2).
 *
 * Nguyên tắc State Truthfulness:
 *  - Mọi lệnh điều khiển từ App hoặc eco_scheduler chỉ đánh dấu bit vào `pending_confirm_mask`
 *    và gửi khung 9 byte `0x12` xuống Main MCU; TUYỆT ĐỐI không tự báo trạng thái giả lên Cloud.
 *  - Chỉ khi nhận khung phản hồi thật (`0x11`/`0x13`/`0x15`/`0x16`) mới cập nhật `confirmed`,
 *    ép Force-Report giá trị thật lên App (`DP_REPT_NO_FILTER_FLAG`) kể cả khi bị Safety Override từ chối.
 *  - Nếu `uart_tx_mgr` thất bại sau 3 lần Retry (fail-fast), module xóa bit chờ và yêu cầu
 *    báo ngược lại trạng thái `confirmed` cũ lên App để tránh kẹt UI.
 */

#include <stdbool.h>
#include <stdint.h>

#include "dp_schema.h"
#include "tuya_cloud_types.h"
#include "uart_proto/uart_parser.h"
#include "uart_proto/uart_tx_mgr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bitmask các DP điều khiển đang chờ Main MCU xác nhận qua UART */
typedef enum {
    DP_CFM_BIT_NONE        = 0U,
    DP_CFM_BIT_SWITCH_HOT  = (1U << 0),   /* DP 101 -> 0x11 */
    DP_CFM_BIT_SWITCH_COLD = (1U << 1),   /* DP 21  -> 0x11 */
    DP_CFM_BIT_CHILD_LOCK  = (1U << 2),   /* DP 15  -> 0x11 */
    DP_CFM_BIT_WASH        = (1U << 3),   /* DP 30  -> 0x11 */
    DP_CFM_BIT_PH_LEVEL    = (1U << 4),   /* DP 102 -> 0x11 */
    DP_CFM_BIT_TEMP_1      = (1U << 5),   /* DP 105 -> 0x13 */
    DP_CFM_BIT_TEMP_2      = (1U << 6),   /* DP 106 -> 0x13 */
    DP_CFM_BIT_TEMP_3      = (1U << 7),   /* DP 107 -> 0x13 */
    DP_CFM_BIT_TEMP_4      = (1U << 8),   /* DP 108 -> 0x13 */
    DP_CFM_BIT_VOL_1       = (1U << 9),   /* DP 109 -> 0x15 */
    DP_CFM_BIT_VOL_2       = (1U << 10),  /* DP 110 -> 0x15 */
    DP_CFM_BIT_VOL_3       = (1U << 11),  /* DP 111 -> 0x15 */
    DP_CFM_BIT_VOL_4       = (1U << 12),  /* DP 112 -> 0x15 */
    DP_CFM_BIT_RESET_1     = (1U << 13),  /* DP 19  -> 0x16 Lõi 1 PP (100%)   */
    DP_CFM_BIT_RESET_2     = (1U << 14),  /* DP 17  -> 0x16 Lõi 2 RO (100%)   */
    DP_CFM_BIT_RESET_3     = (1U << 15),  /* DP 18  -> 0x16 Lõi 3 CTO (100%)  */
    DP_CFM_BIT_RESET_4     = (1U << 16)   /* DP 20  -> 0x16 Lõi 4 CBPA (100%) */
} dp_confirm_bit_t;

#define DP_CFM_MASK_GRP_0X11   (DP_CFM_BIT_SWITCH_HOT | DP_CFM_BIT_SWITCH_COLD | \
                                DP_CFM_BIT_CHILD_LOCK | DP_CFM_BIT_WASH        | \
                                DP_CFM_BIT_PH_LEVEL)
#define DP_CFM_MASK_GRP_0X13   (DP_CFM_BIT_TEMP_1 | DP_CFM_BIT_TEMP_2 | \
                                DP_CFM_BIT_TEMP_3 | DP_CFM_BIT_TEMP_4)
#define DP_CFM_MASK_GRP_0X15   (DP_CFM_BIT_VOL_1  | DP_CFM_BIT_VOL_2  | \
                                DP_CFM_BIT_VOL_3  | DP_CFM_BIT_VOL_4)
#define DP_CFM_MASK_GRP_0X16   (DP_CFM_BIT_RESET_1 | DP_CFM_BIT_RESET_2 | \
                                DP_CFM_BIT_RESET_3 | DP_CFM_BIT_RESET_4)

/**
 * @brief Ảnh chụp trạng thái thật đã được Main MCU xác nhận qua 6 nhóm khung 9 byte.
 */
typedef struct {
    bool     switch_hot;        /* DP 101 */
    bool     switch_cold;       /* DP 21  */
    bool     child_lock;        /* DP 15  */
    bool     wash;              /* DP 30  */
    uint8_t  ph_power_level;    /* DP 102 (1..6, mặc định 4) */
    uint16_t fault_mask;        /* DP 23  (Bit 0..7 E0..E7; Bit 8 dành cho Phase 5) */
    uint8_t  temp_levels[4];    /* DP 105..108 (40..95°C, bước 5) */
    uint16_t volume_levels[4];  /* DP 109..112 (150..1000 mL, bước 50) */
    uint16_t tds_in;            /* DP 2   (0..2000 ppm) */
    uint16_t tds_out;           /* DP 1   (0..1000 ppm) */
    uint8_t  filter_life[4];    /* Lõi 1..4 (DP 3, DP 5, DP 4, DP 6) 0..100% */
    uint16_t water_total;       /* DP 9   (0..65535 L) */
    bool     has_group_0x11;    /* Đã nhận ít nhất 1 khung 0x11 từ Main MCU */
} dp_confirmed_state_t;

/**
 * @brief Khởi tạo Mutex và nạp giá trị mặc định an toàn cho trạng thái xác nhận.
 */
OPERATE_RET dp_confirm_init(void);

/**
 * @brief Quy đổi cặp (sub_cmd, d1) của lệnh `0x12` sang bitmask chờ xác nhận tương ứng.
 */
uint32_t dp_confirm_bit_for_ctrl(uart_ctrl_subcmd_t sub_cmd, uint8_t d1);

/**
 * @brief Đặt bit chờ xác nhận trước khi xếp hàng gửi lệnh `0x12` xuống Main MCU.
 */
void dp_confirm_mark_pending(uint32_t bit_mask);

/**
 * @brief Xóa bit chờ xác nhận (dùng khi xếp hàng thất bại hoặc hết Retry fail-fast)
 *        và trả về bản sao trạng thái thật hiện tại để hoàn tác UI lên App.
 *
 * @param[in]  bit_mask  Bit cần xóa trong `pending_confirm_mask`.
 * @param[out] out_state Bản sao trạng thái xác nhận mới nhất (có thể NULL nếu không cần).
 */
void dp_confirm_clear_and_snapshot(uint32_t bit_mask, dp_confirmed_state_t *out_state);

/**
 * @brief Áp dụng khung nhóm hợp lệ (0x11, 0x13..0x17) từ Main MCU vào trạng thái xác nhận
 *        và tiêu thụ các bit pending tương ứng để kích hoạt Force-Report.
 *
 * @param[in]  frame              Khung 9 byte đã kiểm tra toàn vẹn từ `task_uart_rx`.
 * @param[out] out_resolved_mask  Các bit `pending_confirm_mask` vừa được giải tỏa bởi khung này.
 * @param[out] out_state          Bản sao trạng thái xác nhận sau khi cập nhật (thread-safe).
 * @return OPRT_OK nếu khung hợp lệ về mặt ngữ nghĩa, OPRT_INVALID_PARM nếu payload sai.
 */
OPERATE_RET dp_confirm_apply_mcu_frame(const mcu_group_frame_t *frame,
                                       uint32_t *out_resolved_mask,
                                       dp_confirmed_state_t *out_state);

/**
 * @brief Đọc nhanh bản sao trạng thái xác nhận (thread-safe qua Mutex).
 */
OPERATE_RET dp_confirm_get_snapshot(dp_confirmed_state_t *out_state);

/**
 * @brief Đọc mặt nạ `pending_confirm_mask` hiện tại (dùng để chẩn đoán/Unit Test).
 */
uint32_t dp_confirm_get_pending_mask(void);

#ifdef __cplusplus
}
#endif
