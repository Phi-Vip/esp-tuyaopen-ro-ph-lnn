/**
 * @file dp_shadow.c
 * @brief Triển khai RAM Device Shadow tĩnh trên BSS cho đủ 26 DP, bảo vệ bằng Mutex (Phase 4 - Mục 4.3.A).
 */

#include "dp_engine/dp_shadow.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "tal_log.h"

/* Thời gian chờ khóa Mutex tối đa để không bao giờ gây deadlock giữa Core 0 và Core 1 */
#define DP_SHADOW_MUTEX_TIMEOUT_MS      100U

/* Cấp phát tĩnh 100% trên vùng nhớ BSS — tuyệt đối không malloc/free trên đường nóng */
static device_shadow_t   s_shadow;
static SemaphoreHandle_t s_shadow_mutex = NULL;
static bool              s_inited       = false;

/* Nạp giá trị khởi tạo an toàn theo bảng DP chuẩn 26 DP trước khi Main MCU gửi 0x22 */
static void dp_shadow_init_default_state(dp_shadow_state_t *st)
{
    memset(st, 0, sizeof(*st));
    st->ph_power_level   = RO_PH_LEVEL_DEFAULT;
    st->temp_levels[0]   = RO_TEMP_LEVEL_1_DEFAULT;
    st->temp_levels[1]   = RO_TEMP_LEVEL_2_DEFAULT;
    st->temp_levels[2]   = RO_TEMP_LEVEL_3_DEFAULT;
    st->temp_levels[3]   = RO_TEMP_LEVEL_4_DEFAULT;
    st->volume_levels[0] = RO_VOLUME_LEVEL_1_DEFAULT;
    st->volume_levels[1] = RO_VOLUME_LEVEL_2_DEFAULT;
    st->volume_levels[2] = RO_VOLUME_LEVEL_3_DEFAULT;
    st->volume_levels[3] = RO_VOLUME_LEVEL_4_DEFAULT;
    for (size_t i = 0; i < 4U; i++) {
        st->filter_life[i] = RO_FILTER_LIFE_MAX;
    }
}

static uint16_t dp_shadow_clamp_u16(uint16_t val, uint16_t max_v)
{
    return (val > max_v) ? max_v : val;
}

/* Ranh giới đa luồng: Mọi truy cập vào s_shadow bắt buộc đi qua cặp lock/unlock có timeout */
static bool dp_shadow_lock(void)
{
    if (s_shadow_mutex == NULL) {
        return false;
    }
    return (xSemaphoreTake(s_shadow_mutex, pdMS_TO_TICKS(DP_SHADOW_MUTEX_TIMEOUT_MS)) == pdTRUE);
}

static void dp_shadow_unlock(void)
{
    if (s_shadow_mutex != NULL) {
        (void)xSemaphoreGive(s_shadow_mutex);
    }
}

static void dp_shadow_reset_locked(void)
{
    memset(&s_shadow, 0, sizeof(s_shadow));
    dp_shadow_init_default_state(&s_shadow.mcu_actual);
    dp_shadow_init_default_state(&s_shadow.cloud_reported);
}

OPERATE_RET dp_shadow_init(void)
{
    if (s_inited) {
        return OPRT_OK;
    }

    s_shadow_mutex = xSemaphoreCreateMutex();
    if (s_shadow_mutex == NULL) {
        PR_ERR("[RO_USER | SHADOW] Tao Mutex Device Shadow that bai!");
        return OPRT_MALLOC_FAILED;
    }

    dp_shadow_reset_locked();
    s_inited = true;
    PR_INFO("[RO_USER | SHADOW] Khoi tao RAM Device Shadow BSS OK (%u B, 26 DP)",
            (unsigned)sizeof(s_shadow));
    return OPRT_OK;
}

OPERATE_RET dp_shadow_reset(void)
{
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }
    dp_shadow_reset_locked();
    dp_shadow_unlock();
    return OPRT_OK;
}

uint8_t dp_shadow_grp_bit_for_cmd(uart_proto_cmd_t cmd)
{
    switch (cmd) {
    case UART_CMD_STATUS_GROUP1:
        return DP_SHADOW_GRP_0X11;
    case UART_CMD_TEMP_LEVELS:
        return DP_SHADOW_GRP_0X13;
    case UART_CMD_TDS_VALUES:
        return DP_SHADOW_GRP_0X14;
    case UART_CMD_VOL_LEVELS:
        return DP_SHADOW_GRP_0X15;
    case UART_CMD_FILTER_LIFE:
        return DP_SHADOW_GRP_0X16;
    case UART_CMD_WATER_TOTAL:
        return DP_SHADOW_GRP_0X17;
    default:
        return 0U;
    }
}

OPERATE_RET dp_shadow_apply_mcu_frame(const mcu_group_frame_t *frame,
                                      uint32_t now_ms,
                                      uint32_t *out_resolved_mask,
                                      bool *out_just_6_groups)
{
    if (frame == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (out_resolved_mask != NULL) {
        *out_resolved_mask = 0U;
    }
    if (out_just_6_groups != NULL) {
        *out_just_6_groups = false;
    }

    if (!dp_shadow_lock()) {
        PR_WARN("[RO_USER | SHADOW] Qua han Mutex khi cap nhat khung MCU 0x%02X", (unsigned)frame->cmd);
        return OPRT_COM_ERROR;
    }

    OPERATE_RET rt             = OPRT_OK;
    uint32_t    resolved       = 0U;
    uint8_t     prev_valid_grp = s_shadow.mcu_actual.valid_grp_mask;
    uint8_t     grp_bit        = dp_shadow_grp_bit_for_cmd((uart_proto_cmd_t)frame->cmd);

    switch (frame->cmd) {
    case UART_CMD_STATUS_GROUP1: { /* 0x11: FLAGS | ph_power_level | fault_hi | fault_lo */
        uint8_t  flags  = frame->payload[0];
        uint8_t  ph_lvl = frame->payload[1];
        uint16_t fault  = (uint16_t)(((uint16_t)frame->payload[2] << 8) | frame->payload[3]);

        s_shadow.mcu_actual.switch_hot  = ((flags & UART_FLAG_SWITCH_HOT) != 0U);
        s_shadow.mcu_actual.switch_cold = ((flags & UART_FLAG_SWITCH_COLD) != 0U);
        s_shadow.mcu_actual.child_lock  = ((flags & UART_FLAG_CHILD_LOCK) != 0U);
        s_shadow.mcu_actual.wash        = ((flags & UART_FLAG_WASH) != 0U);

        if ((ph_lvl >= RO_PH_LEVEL_MIN) && (ph_lvl <= RO_PH_LEVEL_MAX)) {
            s_shadow.mcu_actual.ph_power_level = ph_lvl;
        } else {
            PR_WARN("[RO_USER | SHADOW] Khung 0x11 sai cap pH=%u -> giu cu=%u",
                    (unsigned)ph_lvl, (unsigned)s_shadow.mcu_actual.ph_power_level);
        }

        /* Bảo toàn Bit 8 (RO_FAULT_MCU_COMM_LOST) do ESP32 tự tổng hợp, chỉ ghi đè Bit 0..7 từ MCU */
        s_shadow.mcu_actual.fault_mask =
            (uint16_t)((s_shadow.mcu_actual.fault_mask & RO_FAULT_MCU_COMM_LOST) | (fault & 0x00FFU));

        resolved = s_shadow.pending_confirm_mask & DP_CFM_MASK_GRP_0X11;
        s_shadow.pending_confirm_mask &= ~DP_CFM_MASK_GRP_0X11;
        break;
    }

    case UART_CMD_TEMP_LEVELS: { /* 0x13: 4 mức nhiệt 40..95°C (bước 5) */
        for (size_t i = 0; i < 4U; i++) {
            uint8_t t = frame->payload[i];
            if ((t >= RO_TEMP_LEVEL_MIN) && (t <= RO_TEMP_LEVEL_MAX) && ((t % RO_TEMP_LEVEL_STEP) == 0U)) {
                s_shadow.mcu_actual.temp_levels[i] = t;
            } else {
                PR_WARN("[RO_USER | SHADOW] Khung 0x13 sai nhiet cap %u (%u C) -> giu cu=%u C",
                        (unsigned)(i + 1U), (unsigned)t, (unsigned)s_shadow.mcu_actual.temp_levels[i]);
            }
        }
        resolved = s_shadow.pending_confirm_mask & DP_CFM_MASK_GRP_0X13;
        s_shadow.pending_confirm_mask &= ~DP_CFM_MASK_GRP_0X13;
        break;
    }

    case UART_CMD_TDS_VALUES: { /* 0x14: tds_in (D0..D1) | tds_out (D2..D3) */
        uint16_t raw_in   = (uint16_t)(((uint16_t)frame->payload[0] << 8) | frame->payload[1]);
        uint16_t raw_out  = (uint16_t)(((uint16_t)frame->payload[2] << 8) | frame->payload[3]);
        uint16_t new_in   = dp_shadow_clamp_u16(raw_in, RO_TDS_IN_MAX);
        uint16_t new_out  = dp_shadow_clamp_u16(raw_out, RO_TDS_OUT_MAX);
        bool     had_0x14 = ((prev_valid_grp & DP_SHADOW_GRP_0X14) != 0U);

        /* Điểm ngoặt Inactivity Trailing Flush: chỉ làm mới mốc last_tds_rx_ms khi gói 0x14
         * thực sự mang biến động mới (hoặc là gói đầu tiên) để bộ đếm nghỉ 30s chạy đúng khi đứng nước. */
        if (!had_0x14 ||
            (new_in != s_shadow.mcu_actual.tds_in) ||
            (new_out != s_shadow.mcu_actual.tds_out)) {
            s_shadow.last_tds_rx_ms = now_ms;
        }
        s_shadow.mcu_actual.tds_in  = new_in;
        s_shadow.mcu_actual.tds_out = new_out;
        break;
    }

    case UART_CMD_VOL_LEVELS: { /* 0x15: 4 mức dung tích (15..100 x 10 mL, bước 50 mL) */
        for (size_t i = 0; i < 4U; i++) {
            uint8_t  scaled = frame->payload[i];
            uint16_t ml     = (uint16_t)scaled * RO_VOLUME_UART_SCALE;
            if ((ml >= RO_VOLUME_LEVEL_MIN) &&
                (ml <= RO_VOLUME_LEVEL_MAX) &&
                ((ml % RO_VOLUME_LEVEL_STEP) == 0U)) {
                s_shadow.mcu_actual.volume_levels[i] = ml;
            } else {
                PR_WARN("[RO_USER | SHADOW] Khung 0x15 sai dung tich cap %u (raw=%u) -> giu cu=%u mL",
                        (unsigned)(i + 1U), (unsigned)scaled, (unsigned)s_shadow.mcu_actual.volume_levels[i]);
            }
        }
        resolved = s_shadow.pending_confirm_mask & DP_CFM_MASK_GRP_0X15;
        s_shadow.pending_confirm_mask &= ~DP_CFM_MASK_GRP_0X15;
        break;
    }

    case UART_CMD_FILTER_LIFE: { /* 0x16: Tuổi thọ L1(PP), L2(RO), L3(CTO), L4(CBPA) */
        for (size_t i = 0; i < 4U; i++) {
            uint8_t  life      = frame->payload[i];
            uint32_t reset_bit = (uint32_t)DP_CFM_BIT_RESET_1 << i;
            s_shadow.mcu_actual.filter_life[i] = (life > RO_FILTER_LIFE_MAX) ? RO_FILTER_LIFE_MAX : life;

            /* Chỉ giải tỏa cờ pending Reset lõi khi Main MCU xác nhận tầng lõi đã về 100%,
             * tránh gói 0x16 định kỳ (nếu có) ngắt nhầm quá trình chờ Retry lệnh 0x12 D0=0x07. */
            if (((s_shadow.pending_confirm_mask & reset_bit) != 0U) &&
                (s_shadow.mcu_actual.filter_life[i] == RO_FILTER_LIFE_MAX)) {
                resolved |= reset_bit;
                s_shadow.pending_confirm_mask &= ~reset_bit;
                s_shadow.mcu_actual.reset_filter[i] = false;
            }
        }
        break;
    }

    case UART_CMD_WATER_TOTAL: { /* 0x17: water_total BE (0..65535 L) */
        uint16_t new_total = (uint16_t)(((uint16_t)frame->payload[0] << 8) | frame->payload[1]);
        if (((prev_valid_grp & DP_SHADOW_GRP_0X17) != 0U) &&
            (new_total != s_shadow.mcu_actual.water_total)) {
            /* Phiên lấy nước vừa chốt lưu lượng -> kích hoạt mốc để Trailing Flush đồng bộ kèm TDS nếu cần */
            s_shadow.last_tds_rx_ms = now_ms;
        }
        s_shadow.mcu_actual.water_total = new_total;
        break;
    }

    default:
        rt = OPRT_INVALID_PARM;
        break;
    }

    if ((rt == OPRT_OK) && (grp_bit != 0U)) {
        s_shadow.mcu_actual.valid_grp_mask |= grp_bit;

        /* Kích hoạt force_sync_all ngay khoảnh khắc thu đủ trọn bộ 6 nhóm lần đầu (hoặc sau 0x22) */
        bool had_all_6 = ((prev_valid_grp & DP_SHADOW_ALL_UART_GRPS_MASK) == DP_SHADOW_ALL_UART_GRPS_MASK);
        bool has_all_6 = ((s_shadow.mcu_actual.valid_grp_mask & DP_SHADOW_ALL_UART_GRPS_MASK) == DP_SHADOW_ALL_UART_GRPS_MASK);
        if (!had_all_6 && has_all_6) {
            s_shadow.force_sync_all       = true;
            s_shadow.force_sync_grp_mask |= DP_SHADOW_ALL_UART_GRPS_MASK;
            if (out_just_6_groups != NULL) {
                *out_just_6_groups = true;
            }
        }
    }

    if (out_resolved_mask != NULL) {
        *out_resolved_mask = resolved;
    }

    dp_shadow_unlock();
    return rt;
}

OPERATE_RET dp_shadow_update_eco_local(const uint8_t eco_raw[RO_ECO_SCHED_BYTES])
{
    if (eco_raw == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    memcpy(s_shadow.mcu_actual.eco_schedule, eco_raw, RO_ECO_SCHED_BYTES);
    s_shadow.mcu_actual.valid_grp_mask |= DP_SHADOW_GRP_ECO_104;

    dp_shadow_unlock();
    return OPRT_OK;
}

OPERATE_RET dp_shadow_set_mcu_comm_lost(bool comm_lost)
{
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    if (comm_lost) {
        s_shadow.mcu_actual.fault_mask |= RO_FAULT_MCU_COMM_LOST;
    } else {
        s_shadow.mcu_actual.fault_mask &= (uint16_t)(~RO_FAULT_MCU_COMM_LOST);
    }

    dp_shadow_unlock();
    return OPRT_OK;
}

OPERATE_RET dp_shadow_mark_pending(uint32_t bit_mask)
{
    if (bit_mask == 0U) {
        return OPRT_INVALID_PARM;
    }
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    s_shadow.pending_confirm_mask |= bit_mask;

    dp_shadow_unlock();
    return OPRT_OK;
}

OPERATE_RET dp_shadow_clear_pending(uint32_t bit_mask)
{
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    s_shadow.pending_confirm_mask &= ~bit_mask;

    dp_shadow_unlock();
    return OPRT_OK;
}

OPERATE_RET dp_shadow_set_force_sync_all(bool enable)
{
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    s_shadow.force_sync_all = enable;
    if (enable) {
        s_shadow.force_sync_grp_mask = DP_SHADOW_ALL_FORCE_SYNC_MASK;
    } else {
        s_shadow.force_sync_grp_mask = 0U;
    }

    dp_shadow_unlock();
    return OPRT_OK;
}

OPERATE_RET dp_shadow_mark_cloud_reported(uint8_t reported_mask_grps,
                                          const dp_shadow_state_t *synced_state,
                                          uint32_t now_ms,
                                          bool is_telemetry_report)
{
    if (synced_state == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    /* Chỉ ghi đè phần trường của những nhóm thực sự vừa đẩy lên Cloud thành công */
    if ((reported_mask_grps & DP_SHADOW_GRP_0X11) != 0U) {
        s_shadow.cloud_reported.switch_hot     = synced_state->switch_hot;
        s_shadow.cloud_reported.switch_cold    = synced_state->switch_cold;
        s_shadow.cloud_reported.child_lock     = synced_state->child_lock;
        s_shadow.cloud_reported.wash           = synced_state->wash;
        s_shadow.cloud_reported.ph_power_level = synced_state->ph_power_level;
        s_shadow.cloud_reported.fault_mask     = synced_state->fault_mask;
        s_shadow.cloud_reported.valid_grp_mask |= DP_SHADOW_GRP_0X11;
    }
    if ((reported_mask_grps & DP_SHADOW_GRP_0X13) != 0U) {
        memcpy(s_shadow.cloud_reported.temp_levels, synced_state->temp_levels, sizeof(s_shadow.cloud_reported.temp_levels));
        s_shadow.cloud_reported.valid_grp_mask |= DP_SHADOW_GRP_0X13;
    }
    if ((reported_mask_grps & DP_SHADOW_GRP_0X14) != 0U) {
        s_shadow.cloud_reported.tds_in  = synced_state->tds_in;
        s_shadow.cloud_reported.tds_out = synced_state->tds_out;
        s_shadow.cloud_reported.valid_grp_mask |= DP_SHADOW_GRP_0X14;
    }
    if ((reported_mask_grps & DP_SHADOW_GRP_0X15) != 0U) {
        memcpy(s_shadow.cloud_reported.volume_levels, synced_state->volume_levels, sizeof(s_shadow.cloud_reported.volume_levels));
        s_shadow.cloud_reported.valid_grp_mask |= DP_SHADOW_GRP_0X15;
    }
    if ((reported_mask_grps & DP_SHADOW_GRP_0X16) != 0U) {
        memcpy(s_shadow.cloud_reported.filter_life, synced_state->filter_life, sizeof(s_shadow.cloud_reported.filter_life));
        memcpy(s_shadow.cloud_reported.reset_filter, synced_state->reset_filter, sizeof(s_shadow.cloud_reported.reset_filter));
        s_shadow.cloud_reported.valid_grp_mask |= DP_SHADOW_GRP_0X16;
    }
    if ((reported_mask_grps & DP_SHADOW_GRP_0X17) != 0U) {
        s_shadow.cloud_reported.water_total = synced_state->water_total;
        s_shadow.cloud_reported.valid_grp_mask |= DP_SHADOW_GRP_0X17;
    }
    if ((reported_mask_grps & DP_SHADOW_GRP_ECO_104) != 0U) {
        memcpy(s_shadow.cloud_reported.eco_schedule, synced_state->eco_schedule, RO_ECO_SCHED_BYTES);
        s_shadow.cloud_reported.valid_grp_mask |= DP_SHADOW_GRP_ECO_104;
    }

    s_shadow.last_report_ms = now_ms;
    if (is_telemetry_report) {
        s_shadow.last_telemetry_report_ms = now_ms;
    }

    /* Chỉ tắt force_sync_all khi mọi nhóm đã được báo cáo (tránh xóa nhầm khi ECO_104 báo sớm trước 6 khung 0x22) */
    s_shadow.force_sync_grp_mask &= (uint8_t)(~reported_mask_grps);
    if (s_shadow.force_sync_grp_mask == 0U) {
        s_shadow.force_sync_all = false;
    }

    dp_shadow_unlock();
    return OPRT_OK;
}

OPERATE_RET dp_shadow_get_snapshot(device_shadow_t *out_shadow)
{
    if (out_shadow == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    *out_shadow = s_shadow;

    dp_shadow_unlock();
    return OPRT_OK;
}

OPERATE_RET dp_shadow_get_mcu_actual(dp_shadow_state_t *out_actual)
{
    if (out_actual == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!dp_shadow_lock()) {
        return OPRT_COM_ERROR;
    }

    *out_actual = s_shadow.mcu_actual;

    dp_shadow_unlock();
    return OPRT_OK;
}

uint32_t dp_shadow_get_pending_mask(void)
{
    uint32_t mask = 0U;
    if (dp_shadow_lock()) {
        mask = s_shadow.pending_confirm_mask;
        dp_shadow_unlock();
    }
    return mask;
}
