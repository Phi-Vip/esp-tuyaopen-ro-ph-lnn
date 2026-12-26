#pragma once

/**
 * @file dp_schema.h
 * @brief Bảng định nghĩa 26 DP chuẩn, giới hạn tham số và mặt nạ lỗi 16-bit (Single Source of Truth).
 *
 * Đồng bộ 1:1 với docs/KẾ HOẠCH TRIỂN KHAI... (Mục 0.3) và
 * docs/ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md (v1.0).
 *
 * LƯU Ý QUAN TRỌNG (#include_next):
 * TuyaOpen SDK cũng có file nội bộ trùng tên "dp_schema.h" chứa dp_cmd_type_t / dp_obj_recv_t.
 * Do thư mục include/ của ứng dụng được ưu tiên tìm trước, bắt buộc gọi #include_next
 * để nạp header gốc của SDK trước, tránh lỗi che khuất tên file (header shadowing).
 */

#if defined(__GNUC__)
#include_next "dp_schema.h"
#endif

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Tổng số DP chuẩn đăng ký trên PID wni0br8molrcsjmo */
#define RO_DP_TOTAL_COUNT               26U

/* -------------------------------------------------------------------------- */
/* Danh sách 26 Tuya DP ID (Standard + Custom)                                */
/* CẢNH BÁO ĐÁNH SỐ CHÉO LÕI LỌC TRÊN TUYA PLATFORM (RẤT DỄ NHẦM):            */
/*  - Tuổi thọ lõi (RO): DP 3 = Lõi 1 (PP), DP 5 = Lõi 2 (RO),                */
/*                       DP 4 = Lõi 3 (CTO), DP 6 = Lõi 4 (CBPA).             */
/*  - Reset lõi    (RW): DP 19 -> Lõi 1 (D1=0x01), DP 17 -> Lõi 2 (D1=0x02),  */
/*                       DP 18 -> Lõi 3 (D1=0x03), DP 20 -> Lõi 4 (D1=0x04).  */
/* -------------------------------------------------------------------------- */
typedef enum {
    RO_DP_TDS_OUT          = 1,   /* Value RO: TDS sau lọc 0..1000 ppm (bước 1)     */
    RO_DP_TDS_IN           = 2,   /* Value RO: TDS đầu vào 0..2000 ppm (bước 1)     */
    RO_DP_FILTER_LIFE_1    = 3,   /* Value RO: pp_filtertime (Lõi 1 Sơ cấp 0..100%) */
    RO_DP_FILTER_LIFE_3    = 4,   /* Value RO: cto_filtertime (Lõi 3 CTO 0..100%)   */
    RO_DP_FILTER_LIFE_2    = 5,   /* Value RO: ro_filtertime (Lõi 2 RO 0..100%)     */
    RO_DP_FILTER_LIFE_4    = 6,   /* Value RO: cbpa_filtertime (Lõi 4 Khoáng 0..100%)*/
    RO_DP_WATER_TOTAL      = 9,   /* Value RO: Tổng nước 0..65535 L (bão hòa, ko tràn)*/
    RO_DP_CHILD_LOCK       = 15,  /* Bool  RW: Khóa an toàn trẻ em                  */
    RO_DP_RESET_FILTER_2   = 17,  /* Bool  RW: Reset Lõi 2 RO   -> UART D1=0x02     */
    RO_DP_RESET_FILTER_3   = 18,  /* Bool  RW: Reset Lõi 3 CTO  -> UART D1=0x03     */
    RO_DP_RESET_FILTER_1   = 19,  /* Bool  RW: Reset Lõi 1 PP   -> UART D1=0x01     */
    RO_DP_RESET_FILTER_4   = 20,  /* Bool  RW: Reset Lõi 4 CBPA -> UART D1=0x04     */
    RO_DP_SWITCH_COLD      = 21,  /* Bool  RW: Công tắc làm lạnh (switch)           */
    RO_DP_FAULT            = 23,  /* Fault RO: Bitmap cảnh báo lỗi 16-bit (Bit 0..8)*/
    RO_DP_WASH             = 30,  /* Bool  RW: Tự động sục rửa màng RO (auto_clean) */
    RO_DP_SWITCH_HOT       = 101, /* Bool  RW: Công tắc đun nóng (switch_1)         */
    RO_DP_PH_POWER_LEVEL   = 102, /* Value RW: Cấp điện phân pH 1..6 (mặc định 4)   */
    RO_DP_ECO_SCHEDULE     = 104, /* Raw   RW: Lịch Eco 6 byte lưu & chạy trên ESP32*/
    RO_DP_TEMP_LEVEL_1     = 105, /* Value RW: Nhiệt cấp 1: 40..95°C (bước 5, đf 45)*/
    RO_DP_TEMP_LEVEL_2     = 106, /* Value RW: Nhiệt cấp 2: 40..95°C (bước 5, đf 55)*/
    RO_DP_TEMP_LEVEL_3     = 107, /* Value RW: Nhiệt cấp 3: 40..95°C (bước 5, đf 75)*/
    RO_DP_TEMP_LEVEL_4     = 108, /* Value RW: Nhiệt cấp 4: 40..95°C (bước 5, đf 95)*/
    RO_DP_VOLUME_LEVEL_1   = 109, /* Value RW: Dung tích cấp 1: 150..1000mL (bước 50, đf 150) */
    RO_DP_VOLUME_LEVEL_2   = 110, /* Value RW: Dung tích cấp 2: 150..1000mL (bước 50, đf 250) */
    RO_DP_VOLUME_LEVEL_3   = 111, /* Value RW: Dung tích cấp 3: 150..1000mL (bước 50, đf 500) */
    RO_DP_VOLUME_LEVEL_4   = 112  /* Value RW: Dung tích cấp 4: 150..1000mL (bước 50, đf 1000)*/
} ro_dp_id_t;

/* -------------------------------------------------------------------------- */
/* Dải hợp lệ, Bước nhảy (Step) & Giá trị mặc định để Validate đầu vào        */
/* -------------------------------------------------------------------------- */
#define RO_TDS_OUT_MAX                  1000U
#define RO_TDS_IN_MAX                   2000U
#define RO_FILTER_LIFE_MAX              100U
#define RO_WATER_TOTAL_MAX              65535U /* Giữ bão hòa ở 65535, cấm tràn về 0 */

#define RO_PH_LEVEL_MIN                 1U
#define RO_PH_LEVEL_MAX                 6U
#define RO_PH_LEVEL_DEFAULT             4U

#define RO_TEMP_LEVEL_MIN               40U
#define RO_TEMP_LEVEL_MAX               95U
#define RO_TEMP_LEVEL_STEP              5U
#define RO_TEMP_LEVEL_1_DEFAULT         45U
#define RO_TEMP_LEVEL_2_DEFAULT         55U
#define RO_TEMP_LEVEL_3_DEFAULT         75U
#define RO_TEMP_LEVEL_4_DEFAULT         95U

#define RO_VOLUME_LEVEL_MIN             150U
#define RO_VOLUME_LEVEL_MAX             1000U
#define RO_VOLUME_LEVEL_STEP            50U
/* Khúc cua quy đổi UART: chia 10 (150..1000 mL -> 15..100) để vừa khít 1 byte/cấp trong khung 0x15 */
#define RO_VOLUME_UART_SCALE            10U
#define RO_VOLUME_LEVEL_1_DEFAULT       150U
#define RO_VOLUME_LEVEL_2_DEFAULT       250U
#define RO_VOLUME_LEVEL_3_DEFAULT       500U
#define RO_VOLUME_LEVEL_4_DEFAULT       1000U

#define RO_ECO_SCHED_BYTES              6U

/* -------------------------------------------------------------------------- */
/* Mặt nạ lỗi Fault Bitmap (DP 23 — uint16 Big-Endian trên khung UART 0x11)   */
/*  - Bit 0..7 (E0..E7): Do Main MCU phát hiện và gửi lên.                    */
/*  - Bit 8 (mcu_comm_lost): Main MCU luôn gửi 0; ESP32 tự tổng hợp bật lên   */
/*    khi Retry UART thất bại 3 lần và tự xóa khi nhận lại khung hợp lệ.      */
/* -------------------------------------------------------------------------- */
#define RO_FAULT_E0_BOARD_COMM          (1U << 0)  /* E0: Lỗi giao tiếp 2 bo công suất/hiển thị */
#define RO_FAULT_E1_WATER_OVERFLOW      (1U << 1)  /* E1: Tràn nước phím cảm ứng                */
#define RO_FAULT_E2_LOW_FLOW            (1U << 2)  /* E2: Nước yếu (lưu lượng <= 350 mL)        */
#define RO_FAULT_E3_TEMP_SENSOR         (1U << 3)  /* E3: Lỗi cảm biến nhiệt độ                 */
#define RO_FAULT_E4_NO_HEATING          (1U << 4)  /* E4: Lỗi không làm nóng                    */
#define RO_FAULT_E5_OVERHEAT_STEAM      (1U << 5)  /* E5: Quá nhiệt / phì hơi                   */
#define RO_FAULT_E6_ELECTRO_SHORT       (1U << 6)  /* E6: Ngắn mạch bộ điện phân                */
#define RO_FAULT_E7_ELECTRO_OPEN        (1U << 7)  /* E7: Hở mạch bộ điện phân                  */
#define RO_FAULT_MCU_COMM_LOST          (1U << 8)  /* Mất giao tiếp UART ESP32 <-> Main MCU     */
#define RO_FAULT_VALID_MASK             0x01FFU

#ifdef __cplusplus
}
#endif
