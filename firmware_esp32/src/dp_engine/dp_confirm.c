/**
 * @file dp_confirm.c
 * @brief Triển khai Confirm-State và kho lưu trạng thái xác nhận thật từ Main MCU (Phase 3 - Mục 3.C.2).
 */

#include "dp_engine/dp_confirm.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "tal_log.h"

#define DP_CONFIRM_MUTEX_TIMEOUT_MS     100U

static SemaphoreHandle_t    s_confirm_mutex = NULL;
static uint32_t             s_pending_mask  = 0U;
static dp_confirmed_state_t s_confirmed;
static bool                 s_inited        = false;

/* Giới hạn giá trị nguyên nằm trong [min_v, max_v] để bảo vệ bảng trạng thái trước dữ liệu biên */
static uint16_t dp_confirm_clamp_u16(uint16_t val, uint16_t max_v)
{
    return (val > max_v) ? max_v : val;
}

static bool dp_confirm_lock(void)
{
    if (s_confirm_mutex == NULL) {
        return false;
    }
    return (xSemaphoreTake(s_confirm_mutex, pdMS_TO_TICKS(DP_CONFIRM_MUTEX_TIMEOUT_MS)) == pdTRUE);
}

static void dp_confirm_unlock(void)
{
    if (s_confirm_mutex != NULL) {
        (void)xSemaphoreGive(s_confirm_mutex);
    }
}

OPERATE_RET dp_confirm_init(void)
{
    if (s_inited) {
        return OPRT_OK;
    }

    s_confirm_mutex = xSemaphoreCreateMutex();
    if (s_confirm_mutex == NULL) {
        PR_ERR("[RO_USER | DP] Tao Mutex Confirm-State that bai!");
        return OPRT_MALLOC_FAILED;
    }

    memset(&s_confirmed, 0, sizeof(s_confirmed));
    s_confirmed.ph_power_level   = RO_PH_LEVEL_DEFAULT;
    s_confirmed.temp_levels[0]   = RO_TEMP_LEVEL_1_DEFAULT;
    s_confirmed.temp_levels[1]   = RO_TEMP_LEVEL_2_DEFAULT;
    s_confirmed.temp_levels[2]   = RO_TEMP_LEVEL_3_DEFAULT;
    s_confirmed.temp_levels[3]   = RO_TEMP_LEVEL_4_DEFAULT;
    s_confirmed.volume_levels[0] = RO_VOLUME_LEVEL_1_DEFAULT;
    s_confirmed.volume_levels[1] = RO_VOLUME_LEVEL_2_DEFAULT;
    s_confirmed.volume_levels[2] = RO_VOLUME_LEVEL_3_DEFAULT;
    s_confirmed.volume_levels[3] = RO_VOLUME_LEVEL_4_DEFAULT;
    for (size_t i = 0; i < 4U; i++) {
        s_confirmed.filter_life[i] = RO_FILTER_LIFE_MAX;
    }
    s_pending_mask = 0U;
    s_inited       = true;

    return OPRT_OK;
}

uint32_t dp_confirm_bit_for_ctrl(uart_ctrl_subcmd_t sub_cmd, uint8_t d1)
{
    switch (sub_cmd) {
    case UART_CTRL_SWITCH_HOT:
        return DP_CFM_BIT_SWITCH_HOT;
    case UART_CTRL_SWITCH_COLD:
        return DP_CFM_BIT_SWITCH_COLD;
    case UART_CTRL_CHILD_LOCK:
        return DP_CFM_BIT_CHILD_LOCK;
    case UART_CTRL_WASH:
        return DP_CFM_BIT_WASH;
    case UART_CTRL_PH_POWER_LEVEL:
        return DP_CFM_BIT_PH_LEVEL;
    case UART_CTRL_TEMP_LEVEL:
        if ((d1 >= 1U) && (d1 <= 4U)) {
            return (uint32_t)DP_CFM_BIT_TEMP_1 << (d1 - 1U);
        }
        return DP_CFM_BIT_NONE;
    case UART_CTRL_VOL_LEVEL:
        if ((d1 >= 1U) && (d1 <= 4U)) {
            return (uint32_t)DP_CFM_BIT_VOL_1 << (d1 - 1U);
        }
        return DP_CFM_BIT_NONE;
    case UART_CTRL_RESET_FILTER:
        if ((d1 >= 1U) && (d1 <= 4U)) {
            return (uint32_t)DP_CFM_BIT_RESET_1 << (d1 - 1U);
        }
        return DP_CFM_BIT_NONE;
    default:
        return DP_CFM_BIT_NONE;
    }
}

void dp_confirm_mark_pending(uint32_t bit_mask)
{
    if ((bit_mask == 0U) || !dp_confirm_lock()) {
        return;
    }
    s_pending_mask |= bit_mask;
    dp_confirm_unlock();
}

void dp_confirm_clear_and_snapshot(uint32_t bit_mask, dp_confirmed_state_t *out_state)
{
    if (!dp_confirm_lock()) {
        if (out_state != NULL) {
            memset(out_state, 0, sizeof(*out_state));
        }
        return;
    }

    s_pending_mask &= ~bit_mask;
    if (out_state != NULL) {
        *out_state = s_confirmed;
    }
    dp_confirm_unlock();
}

OPERATE_RET dp_confirm_apply_mcu_frame(const mcu_group_frame_t *frame,
                                       uint32_t *out_resolved_mask,
                                       dp_confirmed_state_t *out_state)
{
    if (frame == NULL) {
        return OPRT_INVALID_PARM;
    }

    if (out_resolved_mask != NULL) {
        *out_resolved_mask = 0U;
    }

    if (!dp_confirm_lock()) {
        return OPRT_COM_ERROR;
    }

    OPERATE_RET rt       = OPRT_OK;
    uint32_t    resolved = 0U;

    switch (frame->cmd) {
    case UART_CMD_STATUS_GROUP1: { /* 0x11: FLAGS | ph_power_level | fault_hi | fault_lo */
        uint8_t  flags  = frame->payload[0];
        uint8_t  ph_lvl = frame->payload[1];
        uint16_t fault  = (uint16_t)(((uint16_t)frame->payload[2] << 8) | frame->payload[3]);

        s_confirmed.switch_hot     = ((flags & UART_FLAG_SWITCH_HOT) != 0U);
        s_confirmed.switch_cold    = ((flags & UART_FLAG_SWITCH_COLD) != 0U);
        s_confirmed.child_lock     = ((flags & UART_FLAG_CHILD_LOCK) != 0U);
        s_confirmed.wash           = ((flags & UART_FLAG_WASH) != 0U);
        if ((ph_lvl >= RO_PH_LEVEL_MIN) && (ph_lvl <= RO_PH_LEVEL_MAX)) {
            s_confirmed.ph_power_level = ph_lvl;
        } else {
            PR_WARN("[RO_USER | DP] Khung 0x11 sai cap pH=%u -> giu muc cu=%u",
                    (unsigned)ph_lvl, (unsigned)s_confirmed.ph_power_level);
        }
        /* Phase 3 giữ Bit 0..7 (E0..E7) từ Main MCU; Bit 8 (mcu_comm_lost) kích hoạt ở Phase 5 */
        s_confirmed.fault_mask     = (uint16_t)(fault & 0x00FFU);
        s_confirmed.has_group_0x11 = true;

        resolved = s_pending_mask & DP_CFM_MASK_GRP_0X11;
        s_pending_mask &= ~DP_CFM_MASK_GRP_0X11;
        break;
    }

    case UART_CMD_TEMP_LEVELS: { /* 0x13: temp_level_1..4 (40..95°C, bước 5) */
        for (size_t i = 0; i < 4U; i++) {
            uint8_t t = frame->payload[i];
            if ((t >= RO_TEMP_LEVEL_MIN) && (t <= RO_TEMP_LEVEL_MAX) && ((t % RO_TEMP_LEVEL_STEP) == 0U)) {
                s_confirmed.temp_levels[i] = t;
            } else {
                PR_WARN("[RO_USER | DP] Khung 0x13 sai nhiet cap %u (%u C) -> giu cu=%u C",
                        (unsigned)(i + 1U), (unsigned)t, (unsigned)s_confirmed.temp_levels[i]);
            }
        }
        resolved = s_pending_mask & DP_CFM_MASK_GRP_0X13;
        s_pending_mask &= ~DP_CFM_MASK_GRP_0X13;
        break;
    }

    case UART_CMD_TDS_VALUES: { /* 0x14: tds_in (D0..D1) | tds_out (D2..D3) */
        uint16_t raw_in  = (uint16_t)(((uint16_t)frame->payload[0] << 8) | frame->payload[1]);
        uint16_t raw_out = (uint16_t)(((uint16_t)frame->payload[2] << 8) | frame->payload[3]);
        s_confirmed.tds_in  = dp_confirm_clamp_u16(raw_in, RO_TDS_IN_MAX);
        s_confirmed.tds_out = dp_confirm_clamp_u16(raw_out, RO_TDS_OUT_MAX);
        break;
    }

    case UART_CMD_VOL_LEVELS: { /* 0x15: vol_level_1..4 (15..100 x 10 mL, bước 5) */
        for (size_t i = 0; i < 4U; i++) {
            uint8_t scaled = frame->payload[i];
            uint16_t ml    = (uint16_t)scaled * RO_VOLUME_UART_SCALE;
            if ((ml >= RO_VOLUME_LEVEL_MIN) &&
                (ml <= RO_VOLUME_LEVEL_MAX) &&
                ((ml % RO_VOLUME_LEVEL_STEP) == 0U)) {
                s_confirmed.volume_levels[i] = ml;
            } else {
                PR_WARN("[RO_USER | DP] Khung 0x15 sai dung tich cap %u (raw=%u) -> giu cu=%u mL",
                        (unsigned)(i + 1U), (unsigned)scaled, (unsigned)s_confirmed.volume_levels[i]);
            }
        }
        resolved = s_pending_mask & DP_CFM_MASK_GRP_0X15;
        s_pending_mask &= ~DP_CFM_MASK_GRP_0X15;
        break;
    }

    case UART_CMD_FILTER_LIFE: { /* 0x16: D0=L1(PP), D1=L2(RO), D2=L3(CTO), D3=L4(CBPA) */
        for (size_t i = 0; i < 4U; i++) {
            uint8_t  life      = frame->payload[i];
            uint32_t reset_bit = (uint32_t)DP_CFM_BIT_RESET_1 << i;
            s_confirmed.filter_life[i] = (life > RO_FILTER_LIFE_MAX) ? RO_FILTER_LIFE_MAX : life;

            /* Chỉ giải tỏa cờ pending Reset lõi khi Main MCU xác nhận tầng lõi đã về 100%,
             * tránh gói 0x16 định kỳ (nếu có) ngắt nhầm quá trình chờ Retry của lệnh 0x12 D0=0x07. */
            if (((s_pending_mask & reset_bit) != 0U) && (s_confirmed.filter_life[i] == RO_FILTER_LIFE_MAX)) {
                resolved |= reset_bit;
                s_pending_mask &= ~reset_bit;
            }
        }
        break;
    }

    case UART_CMD_WATER_TOTAL: { /* 0x17: water_total BE (0..65535 L, bão hòa) */
        s_confirmed.water_total = (uint16_t)(((uint16_t)frame->payload[0] << 8) | frame->payload[1]);
        break;
    }

    default:
        rt = OPRT_INVALID_PARM;
        break;
    }

    if (out_resolved_mask != NULL) {
        *out_resolved_mask = resolved;
    }
    if (out_state != NULL) {
        *out_state = s_confirmed;
    }

    dp_confirm_unlock();
    return rt;
}

OPERATE_RET dp_confirm_get_snapshot(dp_confirmed_state_t *out_state)
{
    if (out_state == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!dp_confirm_lock()) {
        return OPRT_COM_ERROR;
    }
    *out_state = s_confirmed;
    dp_confirm_unlock();
    return OPRT_OK;
}

uint32_t dp_confirm_get_pending_mask(void)
{
    uint32_t mask = 0U;
    if (dp_confirm_lock()) {
        mask = s_pending_mask;
        dp_confirm_unlock();
    }
    return mask;
}
