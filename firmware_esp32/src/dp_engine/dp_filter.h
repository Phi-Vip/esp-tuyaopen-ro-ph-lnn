#pragma once

/**
 * @file dp_filter.h
 * @brief Bộ lọc Deadband, Throttling, Urgent Bypass, Batch Coalescing & Inactivity Trailing Flush (Phase 4 - Mục 4.3.B).
 *
 * Nguyên tắc vận hành:
 *  - Urgent Bypass (< 500 ms): Mọi thay đổi ở nhóm 0x11 (switch, pH, fault), 0x13 (4 mức nhiệt),
 *    0x15 (4 mức lượng nước), reset lõi 0x16 hoặc đang có `pending_confirm_mask` (kể cả khi Safety Override
 *    giữ nguyên giá trị cũ) đều xuyên qua bộ lọc ngay lập tức.
 *  - Deadband + Throttling (15–30s): Nhóm cảm biến 0x14 (|ΔTDS| >= 3 ppm) và 0x17 (Δnước >= 1 L)
 *    bị giữ trong cửa sổ RO_TELEMETRY_THROTTLE_MS (20s) và gom chung Batch `dp_obj_t[]`.
 *  - Inactivity Trailing Flush (30s): Sau RO_INACTIVITY_FLUSH_MS (30s) kể từ gói 0x14 biến động cuối cùng,
 *    chốt phần lệch còn lại (dù < 3 ppm) để App hiển thị đúng giá trị cuối phiên lọc.
 */

#include <stdbool.h>
#include <stdint.h>

#include "app_config.h"
#include "dp_engine/dp_shadow.h"
#include "dp_schema.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Kế hoạch đẩy Batch `dp_obj_t[]` lên Cloud/LAN do `dp_filter_evaluate()` tạo ra.
 *
 * CẢNH BÁO STACK: Struct này chứa mảng `dp_obj_t[RO_DP_TOTAL_COUNT]` (~400+ byte);
 * bên gọi trên Core 1 phải đặt biến này ở vùng tĩnh BSS (`static`), không khai báo cục bộ trên stack task.
 */
typedef struct {
    dp_obj_t dps[RO_DP_TOTAL_COUNT]; /* Mảng gộp Batch tối đa 25 Object DP */
    uint16_t dp_count;               /* Số phần tử hợp lệ trong dps[]     */
    uint8_t  reported_grp_mask;      /* Mặt nạ nhóm DP_SHADOW_GRP_* có mặt trong Batch */
    bool     is_urgent;              /* true nếu cần đẩy tức thời (Urgent Bypass)      */
    bool     is_trailing_flush;      /* true nếu đây là gói chốt cuối phiên sau 30s    */
    bool     is_telemetry_batch;     /* true nếu Batch chứa 0x14/0x17 (cập nhật Throttle) */
    bool     use_no_filter_flag;     /* true nếu cần DP_REPT_NO_FILTER_FLAG (Confirm/Force) */
    bool     sync_eco_raw;           /* true nếu cần đẩy kèm RAW DP 104 (force_sync)   */
} dp_filter_plan_t;

/**
 * @brief Bộ đếm quan trắc hiệu quả lọc băng thông cho `task_sys_monitor` và `ro_status`.
 */
typedef struct {
    uint32_t uart_rx_cnt;         /* Tổng khung nhóm (0x11, 0x13..0x17) đã đi qua bộ lọc */
    uint32_t cloud_tx_cnt;        /* Tổng lần phát gói gộp lên Cloud/LAN thành công       */
    uint32_t urgent_bypass_cnt;   /* Số lần đẩy qua nhánh Urgent Bypass (< 500 ms)        */
    uint32_t trailing_flush_cnt;  /* Số lần đẩy chốt cuối phiên sau 30s ngừng biến động  */
    uint32_t deadband_drop_cnt;   /* Số lượt khung cảm biến được lọc/gom, không phát MQTT */
    uint8_t  saved_pct;           /* Tỷ lệ tiết kiệm băng thông (%) = (rx - tx) / rx      */
} dp_filter_stats_t;

/**
 * @brief Khởi tạo / đặt lại bộ đếm thống kê của bộ lọc dữ liệu.
 */
void dp_filter_init(void);

/**
 * @brief Đánh giá ảnh chụp `device_shadow_t` để quyết định danh sách DP cần gom Batch đẩy lên Cloud/LAN.
 *
 * @param[in]  shadow             Bản sao RAM Shadow lấy qua Mutex trước khi gọi (hàm không khóa Mutex).
 * @param[in]  now_ms             Mốc thời gian hệ thống hiện tại (ms).
 * @param[in]  just_resolved_mask Bitmask lệnh `0x12` vừa được khung UART mới nhất xác nhận trong nhịp này.
 * @param[out] out_plan           Kế hoạch Batch `dp_obj_t[]` đầu ra (cấp phát bởi bên gọi trên BSS).
 * @return true nếu có ít nhất 1 Object DP hoặc `sync_eco_raw` cần gửi; false nếu không có gì cần đẩy.
 */
bool dp_filter_evaluate(const device_shadow_t *shadow,
                        uint32_t now_ms,
                        uint32_t just_resolved_mask,
                        dp_filter_plan_t *out_plan);

/**
 * @brief Ghi nhận 1 khung trạng thái từ Main MCU vừa đi qua tầng lọc (`uart_rx_cnt++`).
 *
 * @param[in] cmd            Mã lệnh khung (0x11, 0x13..0x17).
 * @param[in] emitted_report true nếu khung này dẫn tới phát một gói Batch lên Cloud/LAN.
 */
void dp_filter_record_uart_rx(uint8_t cmd, bool emitted_report);

/**
 * @brief Ghi nhận 1 lần phát Batch lên Cloud/LAN thành công theo kế hoạch đã tạo (`cloud_tx_cnt++`).
 */
void dp_filter_record_cloud_tx(const dp_filter_plan_t *plan);

/**
 * @brief Đọc bản sao bộ đếm hiệu quả lọc kèm `saved_pct` đã tính sẵn (chống chia 0).
 */
void dp_filter_get_stats(dp_filter_stats_t *out_stats);

#ifdef __cplusplus
}
#endif
