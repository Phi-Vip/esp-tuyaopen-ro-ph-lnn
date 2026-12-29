#pragma once

/**
 * @file dp_shadow.h
 * @brief RAM Device Shadow tĩnh trên BSS cho đủ 26 DP, bảo vệ bằng Mutex (Phase 4 - Mục 4.3.A).
 *
 * Trách nhiệm của module:
 *  - Lưu tách biệt 2 bản sao trạng thái đầy đủ 26 DP trên vùng nhớ BSS (tuyệt đối không malloc/free):
 *    + `mcu_actual`: Trạng thái thực tế mới nhất nhận từ Main MCU (6 nhóm 0x11, 0x13..0x17) và lịch Eco.
 *    + `cloud_reported`: Trạng thái gần nhất đã báo cáo thành công lên Cloud/LAN TuyaOpen.
 *  - Theo dõi `pending_confirm_mask` (các lệnh 0x12 đang chờ MCU xác nhận), `force_sync_all`
 *    (ép đồng bộ đủ 26 DP không qua Deadband khi vừa Online/0x22) và timestamp `last_report_ms` /
 *    `last_tds_rx_ms` phục vụ bộ lọc Deadband, Throttling & Inactivity Trailing Flush (Mục 4.3.B).
 *  - Bọc toàn bộ thao tác đọc/ghi bằng FreeRTOS Mutex (timeout 100 ms), không giữ Mutex qua lời gọi I/O.
 */

#include <stdbool.h>
#include <stdint.h>

#include "dp_engine/dp_confirm.h"
#include "dp_schema.h"
#include "tuya_cloud_types.h"
#include "uart_proto/uart_parser.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bitmask đánh dấu từng nhóm dữ liệu đã hợp lệ hoặc cần ép đồng bộ lại từ đầu */
#define DP_SHADOW_GRP_0X11              (1U << 0)  /* Nhóm 1: Switch, pH, Fault  */
#define DP_SHADOW_GRP_0X13              (1U << 1)  /* Nhóm 2: 4 mức nhiệt        */
#define DP_SHADOW_GRP_0X14              (1U << 2)  /* Nhóm 3: TDS in/out         */
#define DP_SHADOW_GRP_0X15              (1U << 3)  /* Nhóm 4: 4 mức dung tích    */
#define DP_SHADOW_GRP_0X16              (1U << 4)  /* Nhóm 5: 4 tầng lõi lọc     */
#define DP_SHADOW_GRP_0X17              (1U << 5)  /* Nhóm 6: Tổng lượng nước    */
#define DP_SHADOW_GRP_ECO_104           (1U << 6)  /* Lịch Eco 6 byte (DP 104)   */
#define DP_SHADOW_ALL_UART_GRPS_MASK    0x3FU
#define DP_SHADOW_ALL_FORCE_SYNC_MASK   0x7FU

/**
 * @brief Ảnh chụp đầy đủ 26 DP chuẩn trên RAM (dùng chung cho `mcu_actual` và `cloud_reported`).
 */
typedef struct {
    bool     switch_hot;                        /* DP 101: Đun nóng               */
    bool     switch_cold;                       /* DP 21 : Làm lạnh               */
    bool     child_lock;                        /* DP 15 : Khóa trẻ em            */
    bool     wash;                              /* DP 30 : Sục rửa màng RO        */
    bool     reset_filter[4];                   /* DP 19, 17, 18, 20: Reset L1..4 */
    uint8_t  ph_power_level;                    /* DP 102: Cấp pH (1..6)          */
    uint8_t  eco_schedule[RO_ECO_SCHED_BYTES];  /* DP 104: Lịch Eco 6 byte        */
    uint8_t  temp_levels[4];                    /* DP 105..108: Nhiệt (40..95 C)  */
    uint8_t  filter_life[4];                    /* DP 3, 5, 4, 6: Tuổi thọ (0..100%) */
    uint16_t fault_mask;                        /* DP 23 : Fault bitmap Bit 0..8  */
    uint16_t tds_in;                            /* DP 2  : TDS vào (0..2000 ppm)  */
    uint16_t tds_out;                           /* DP 1  : TDS ra (0..1000 ppm)   */
    uint16_t water_total;                       /* DP 9  : Tổng nước (0..65535 L) */
    uint16_t volume_levels[4];                  /* DP 109..112: Lượng (150..1000mL) */
    uint8_t  valid_grp_mask;                    /* Mặt nạ các nhóm đã có dữ liệu thật */
} dp_shadow_state_t;

/**
 * @brief Cấu trúc RAM Device Shadow hoàn chỉnh cấp phát tĩnh trên vùng nhớ BSS.
 */
typedef struct {
    dp_shadow_state_t mcu_actual;               /* Trạng thái thực tế mới nhất từ MCU */
    dp_shadow_state_t cloud_reported;           /* Trạng thái đã đẩy lên Cloud/LAN    */
    uint32_t          last_report_ms;           /* Mốc ms lần đẩy báo cáo gần nhất    */
    uint32_t          last_telemetry_report_ms; /* Mốc ms lần đẩy TDS/nước gần nhất   */
    uint32_t          last_tds_rx_ms;           /* Mốc ms gói 0x14 biến động gần nhất */
    uint32_t          pending_confirm_mask;     /* Bitmask lệnh 0x12 chờ MCU xác nhận */
    bool              force_sync_all;           /* Ép đồng bộ toàn bộ không qua lọc   */
    uint8_t           force_sync_grp_mask;      /* Mặt nạ từng nhóm chờ ép đồng bộ    */
} device_shadow_t;

/**
 * @brief Khởi tạo Mutex bảo vệ và nạp giá trị mặc định an toàn vào Device Shadow tĩnh trên BSS.
 *
 * @return OPRT_OK nếu khởi tạo thành công; OPRT_MALLOC_FAILED nếu tạo Mutex thất bại.
 */
OPERATE_RET dp_shadow_init(void);

/**
 * @brief Đặt lại nội dung Shadow về mặc định ban đầu (giữ nguyên Mutex đã cấp phát).
 *
 * @return OPRT_OK nếu thành công; OPRT_COM_ERROR nếu chưa khởi tạo hoặc quá hạn Mutex.
 */
OPERATE_RET dp_shadow_reset(void);

/**
 * @brief Quy đổi mã lệnh UART (0x11, 0x13..0x17) sang bit nhóm `DP_SHADOW_GRP_*`.
 */
uint8_t dp_shadow_grp_bit_for_cmd(uart_proto_cmd_t cmd);

/**
 * @brief Áp dụng một khung 9 byte hợp lệ từ Main MCU vào `mcu_actual`, cập nhật `last_tds_rx_ms`
 *        nếu nhóm `0x14` biến động và tiêu thụ các bit `pending_confirm_mask` đã xác nhận.
 *
 * @param[in]  frame              Khung 9 byte nhận từ `task_uart_rx`.
 * @param[in]  now_ms             Thời gian hệ thống hiện tại (ms) để cập nhật mốc biến động.
 * @param[out] out_resolved_mask  Bitmask các lệnh chờ vừa được khung này xác nhận (có thể NULL).
 * @param[out] out_just_6_groups  Đặt true nếu khung này vừa hoàn tất đủ cả 6 nhóm đầu tiên (có thể NULL).
 * @return OPRT_OK nếu hợp lệ; OPRT_INVALID_PARM nếu tham số lỗi; OPRT_COM_ERROR nếu lỗi Mutex.
 */
OPERATE_RET dp_shadow_apply_mcu_frame(const mcu_group_frame_t *frame,
                                      uint32_t now_ms,
                                      uint32_t *out_resolved_mask,
                                      bool *out_just_6_groups);

/**
 * @brief Cập nhật bản ghi lịch Eco 6 byte (`DP 104`) vào `mcu_actual` và bật cờ nhóm hợp lệ.
 *
 * @param[in] eco_raw Con trỏ đúng 6 byte cấu hình lịch Eco.
 * @return OPRT_OK nếu thành công; OPRT_INVALID_PARM nếu NULL; OPRT_COM_ERROR nếu lỗi Mutex.
 */
OPERATE_RET dp_shadow_update_eco_local(const uint8_t eco_raw[RO_ECO_SCHED_BYTES]);

/**
 * @brief Cập nhật Bit 8 (`RO_FAULT_MCU_COMM_LOST`) trên `mcu_actual.fault_mask` mà không xóa Bit 0..7.
 */
OPERATE_RET dp_shadow_set_mcu_comm_lost(bool comm_lost);

/**
 * @brief Đặt bit chờ xác nhận vào `pending_confirm_mask` trước khi gửi lệnh `0x12`.
 */
OPERATE_RET dp_shadow_mark_pending(uint32_t bit_mask);

/**
 * @brief Xóa bit chờ xác nhận khi hủy lệnh / hết 3 lần Retry fail-fast.
 */
OPERATE_RET dp_shadow_clear_pending(uint32_t bit_mask);

/**
 * @brief Kích hoạt hoặc tắt cờ `force_sync_all` (khi lên `CLOUD_ONLINE`, reconnect hoặc nhận đủ 6 nhóm).
 *
 * Khi `enable == true`, toàn bộ 7 bit trong `force_sync_grp_mask` được bật để đồng bộ đủ 26 DP.
 */
OPERATE_RET dp_shadow_set_force_sync_all(bool enable);

/**
 * @brief Ghi nhận các DP đã được báo cáo thành công lên Cloud/LAN vào `cloud_reported` và cập nhật timestamp.
 *
 * @param[in] reported_mask_grps  Mặt nạ các nhóm (`DP_SHADOW_GRP_*`) vừa được báo cáo thành công.
 * @param[in] synced_state        Ảnh trạng thái thực tế đã gửi đi (thường lấy từ `mcu_actual` lúc lọc).
 * @param[in] now_ms              Thời điểm hoàn tất gửi báo cáo (ms).
 * @param[in] is_telemetry_report true nếu gói gửi có chứa dữ liệu cảm biến `0x14`/`0x17` (cập nhật chu kỳ Throttle).
 * @return OPRT_OK nếu cập nhật thành công.
 */
OPERATE_RET dp_shadow_mark_cloud_reported(uint8_t reported_mask_grps,
                                          const dp_shadow_state_t *synced_state,
                                          uint32_t now_ms,
                                          bool is_telemetry_report);

/**
 * @brief Lấy bản sao đồng bộ toàn bộ `device_shadow_t` qua Mutex (dùng để lọc & báo cáo ngoài vùng khóa).
 */
OPERATE_RET dp_shadow_get_snapshot(device_shadow_t *out_shadow);

/**
 * @brief Lấy nhanh bản sao `mcu_actual` (hữu ích cho `eco_scheduler` và UI rollback).
 */
OPERATE_RET dp_shadow_get_mcu_actual(dp_shadow_state_t *out_actual);

/**
 * @brief Đọc nhanh `pending_confirm_mask` hiện tại (thread-safe).
 */
uint32_t dp_shadow_get_pending_mask(void);

#ifdef __cplusplus
}
#endif
