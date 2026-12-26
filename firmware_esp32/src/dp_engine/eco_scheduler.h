#pragma once

/**
 * @file eco_scheduler.h
 * @brief Bộ lập lịch tiết kiệm điện (DP 104 — 6 byte Raw) chạy cục bộ trên ESP32 (Phase 3 - Mục 3.C.3).
 *
 * Cấu trúc 6 byte Raw:
 *   [0] Enable     : 0 = Tắt, 1 = Bật
 *   [1] Start_Hour : 0..23
 *   [2] Start_Min  : 0..59
 *   [3] End_Hour   : 0..23
 *   [4] End_Min    : 0..59
 *   [5] Days_Mask  : Bit 0 = Thứ 2 .. Bit 5 = Thứ 7, Bit 6 = Chủ Nhật (0x00..0x7F)
 *
 * Các chốt chặn an toàn:
 *  - Chỉ thực thi khi giờ địa phương UTC+7 hợp lệ (`year >= 2025`).
 *  - Hỗ trợ khung giờ vắt qua nửa đêm (VD 22:30 -> 06:00) theo ngày bắt đầu khung ngủ.
 *  - Đối chiếu theo khoảng thời gian (interval) để không lỡ lệnh tắt khi cúp điện giữa chừng,
 *    đồng thời tôn trọng thao tác bật/tắt thủ công của người dùng trong khung giờ đó.
 *  - Bảo toàn trạng thái `switch_hot`/`switch_cold` trước giờ ngủ để khi thức chỉ bật lại khối trước đó vốn đang ON.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dp_schema.h"
#include "tal_time_service.h"
#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ECO_SCHED_MIN_VALID_YEAR        2025

/**
 * @brief Cấu trúc giải mã của lịch Eco 6 byte.
 */
typedef struct {
    uint8_t enable;     /* 0 hoặc 1 */
    uint8_t start_hour; /* 0..23 */
    uint8_t start_min;  /* 0..59 */
    uint8_t end_hour;   /* 0..23 */
    uint8_t end_min;    /* 0..59 */
    uint8_t days_mask;  /* Bit 0=T2 .. Bit 6=CN (0x00..0x7F) */
} eco_schedule_cfg_t;

/**
 * @brief Callback gửi lệnh điều khiển công tắc nóng/lạnh do bộ lịch phát sinh xuống tầng DP/UART.
 *
 * @param[in] set_hot  true nếu cần gửi lệnh cho `switch_hot`.
 * @param[in] hot_on   Giá trị mong muốn của `switch_hot` (chỉ có nghĩa khi `set_hot == true`).
 * @param[in] set_cold true nếu cần gửi lệnh cho `switch_cold`.
 * @param[in] cold_on  Giá trị mong muốn của `switch_cold` (chỉ có nghĩa khi `set_cold == true`).
 */
typedef void (*eco_sched_apply_cb_t)(bool set_hot, bool hot_on, bool set_cold, bool cold_on);

/**
 * @brief Callback tùy chọn cung cấp giờ địa phương UTC+7 (NULL = dùng tuya_time_sync_get_local mặc định).
 * Mở sẵn để Unit Test bơm thời gian giả lập qua nửa đêm và cúp điện.
 */
typedef OPERATE_RET (*eco_sched_time_fn_t)(POSIX_TM_S *out_tm);

/**
 * @brief Cấu hình khởi tạo cho `eco_scheduler`.
 */
typedef struct {
    eco_sched_apply_cb_t apply_cb; /* Callback phát lệnh 0x12 qua Confirm-State */
    eco_sched_time_fn_t  time_fn;  /* NULL = tuya_time_sync_get_local()        */
} eco_sched_cfg_t;

/**
 * @brief Kiểm tra hợp lệ mảng 6 byte cấu hình `DP 104`.
 *
 * @param[in] raw Con trỏ mảng byte nhận từ Cloud/App.
 * @param[in] len Độ dài byte (bắt buộc == 6).
 * @return true nếu hợp lệ, false nếu sai độ dài hoặc giá trị ngoài biên.
 */
bool eco_sched_validate_raw(const uint8_t *raw, size_t len);

/**
 * @brief Khởi tạo `eco_scheduler`, nạp cấu hình 6 byte & ngữ cảnh ngủ trước đó từ NVS (tal_kv).
 */
OPERATE_RET eco_sched_init(const eco_sched_cfg_t *cfg);

/**
 * @brief Cập nhật cấu hình lịch Eco mới từ `DP 104`, lưu bền vững vào NVS và đặt lại chu kỳ đánh giá.
 */
OPERATE_RET eco_sched_update_raw(const uint8_t *raw, size_t len);

/**
 * @brief Lấy bản sao mảng 6 byte `DP 104` đang lưu để báo cáo đồng bộ lên Cloud/App.
 */
void eco_sched_get_raw(uint8_t out_raw[RO_ECO_SCHED_BYTES]);

/**
 * @brief Ghi nhận người dùng vừa thao tác bật/tắt thủ công nóng/lạnh (từ App hoặc phím cảm ứng MCU)
 *        để `eco_scheduler` tôn trọng thao tác thủ công trong suốt khung giờ ngủ hiện tại.
 */
void eco_sched_notify_manual_override(void);

/**
 * @brief Chạy một nhịp đánh giá lịch Eco theo giờ địa phương hiện tại (gọi mỗi ~1s từ `task_dp_engine`).
 *
 * @param[in] cur_hot    Trạng thái thật hiện tại của `switch_hot` (từ `dp_confirm`).
 * @param[in] cur_cold   Trạng thái thật hiện tại của `switch_cold` (từ `dp_confirm`).
 * @param[in] mcu_synced true khi đã nhận ít nhất 1 khung `0x11` từ Main MCU để tránh đọc nhầm trạng thái khởi tạo.
 */
void eco_sched_tick(bool cur_hot, bool cur_cold, bool mcu_synced);

/**
 * @brief Kiểm tra hiện tại máy có đang nằm trong khung giờ nghỉ Eco hay không.
 */
bool eco_sched_is_active_window(void);

#ifdef __cplusplus
}
#endif
