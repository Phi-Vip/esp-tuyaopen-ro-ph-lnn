/**
 * @file dp_filter.c
 * @brief Triển khai bộ lọc Deadband, Throttling, Urgent Bypass, Batch Coalescing & Trailing Flush (Phase 4 - Mục 4.3.B).
 */

#include "dp_engine/dp_filter.h"

#include <string.h>

/* Bộ đếm nội bộ chỉ cập nhật trên ngữ cảnh Core 1 (task_dp_engine) và đọc tuần tự bởi sys_monitor */
static dp_filter_stats_t s_filter_stats;

static uint16_t dp_filter_abs_diff_u16(uint16_t a, uint16_t b)
{
    return (a >= b) ? (uint16_t)(a - b) : (uint16_t)(b - a);
}

static void dp_filter_push_bool(dp_filter_plan_t *plan, uint8_t id, bool val)
{
    if (plan->dp_count < RO_DP_TOTAL_COUNT) {
        plan->dps[plan->dp_count++] = (dp_obj_t){
            .id    = id,
            .type  = PROP_BOOL,
            .value = {.dp_bool = val}
        };
    }
}

static void dp_filter_push_value(dp_filter_plan_t *plan, uint8_t id, int value)
{
    if (plan->dp_count < RO_DP_TOTAL_COUNT) {
        plan->dps[plan->dp_count++] = (dp_obj_t){
            .id    = id,
            .type  = PROP_VALUE,
            .value = {.dp_value = value}
        };
    }
}

static void dp_filter_push_bitmap(dp_filter_plan_t *plan, uint8_t id, uint32_t bitmap)
{
    if (plan->dp_count < RO_DP_TOTAL_COUNT) {
        plan->dps[plan->dp_count++] = (dp_obj_t){
            .id    = id,
            .type  = PROP_BITMAP,
            .value = {.dp_bitmap = bitmap}
        };
    }
}

void dp_filter_init(void)
{
    memset(&s_filter_stats, 0, sizeof(s_filter_stats));
}

bool dp_filter_evaluate(const device_shadow_t *shadow,
                        uint32_t now_ms,
                        uint32_t just_resolved_mask,
                        dp_filter_plan_t *out_plan)
{
    if ((shadow == NULL) || (out_plan == NULL)) {
        return false;
    }

    memset(out_plan, 0, sizeof(*out_plan));

    const dp_shadow_state_t *act = &shadow->mcu_actual;
    const dp_shadow_state_t *rep = &shadow->cloud_reported;

    /* Chỉ ép đẩy Confirm-State tại ĐÚNG nhịp nhận khung UART giải tỏa cờ pending
     * (just_resolved_mask != 0). TUYỆT ĐỐI không dùng pending_confirm_mask khi đang chờ,
     * tránh bắn sớm trạng thái cũ lên App trước khi Main MCU kịp trả khung 0x11/0x13/0x15. */
    uint32_t effective_cfm = just_resolved_mask;
    uint8_t  force_grps    = shadow->force_sync_grp_mask;

    /* ---------------------------------------------------------------------- */
    /* 1. Nhóm 0x11 (Công tắc Nóng/Lạnh, Khóa, Sục rửa, pH, Fault) -> Urgent  */
    /* ---------------------------------------------------------------------- */
    if ((act->valid_grp_mask & DP_SHADOW_GRP_0X11) != 0U) {
        bool     force_11  = ((force_grps & DP_SHADOW_GRP_0X11) != 0U) ||
                             ((rep->valid_grp_mask & DP_SHADOW_GRP_0X11) == 0U);
        bool     cfm_11    = ((effective_cfm & DP_CFM_MASK_GRP_0X11) != 0U);
        uint16_t start_cnt = out_plan->dp_count;

        if (force_11 || (act->switch_hot != rep->switch_hot) ||
            ((effective_cfm & DP_CFM_BIT_SWITCH_HOT) != 0U)) {
            dp_filter_push_bool(out_plan, RO_DP_SWITCH_HOT, act->switch_hot);
        }
        if (force_11 || (act->switch_cold != rep->switch_cold) ||
            ((effective_cfm & DP_CFM_BIT_SWITCH_COLD) != 0U)) {
            dp_filter_push_bool(out_plan, RO_DP_SWITCH_COLD, act->switch_cold);
        }
        if (force_11 || (act->child_lock != rep->child_lock) ||
            ((effective_cfm & DP_CFM_BIT_CHILD_LOCK) != 0U)) {
            dp_filter_push_bool(out_plan, RO_DP_CHILD_LOCK, act->child_lock);
        }
        if (force_11 || (act->wash != rep->wash) ||
            ((effective_cfm & DP_CFM_BIT_WASH) != 0U)) {
            dp_filter_push_bool(out_plan, RO_DP_WASH, act->wash);
        }
        if (force_11 || (act->ph_power_level != rep->ph_power_level) ||
            ((effective_cfm & DP_CFM_BIT_PH_LEVEL) != 0U)) {
            dp_filter_push_value(out_plan, RO_DP_PH_POWER_LEVEL, (int)act->ph_power_level);
        }
        /* Nếu có lệnh Confirm-State đang bị lỗi Safety Override chặn, đẩy kèm Fault dù fault cũ giống cloud_reported */
        if (force_11 || (act->fault_mask != rep->fault_mask) ||
            (cfm_11 && (act->fault_mask != 0U))) {
            dp_filter_push_bitmap(out_plan, RO_DP_FAULT, (uint32_t)act->fault_mask);
        }

        if (out_plan->dp_count > start_cnt) {
            out_plan->reported_grp_mask |= DP_SHADOW_GRP_0X11;
            out_plan->is_urgent          = true;
            if (force_11 || cfm_11) {
                out_plan->use_no_filter_flag = true;
            }
        }
    }

    /* ---------------------------------------------------------------------- */
    /* 2. Nhóm 0x13 (4 mức nhiệt nóng nhanh DP 105..108) -> Urgent Bypass     */
    /* ---------------------------------------------------------------------- */
    if ((act->valid_grp_mask & DP_SHADOW_GRP_0X13) != 0U) {
        bool     force_13  = ((force_grps & DP_SHADOW_GRP_0X13) != 0U) ||
                             ((rep->valid_grp_mask & DP_SHADOW_GRP_0X13) == 0U);
        uint16_t start_cnt = out_plan->dp_count;

        for (size_t i = 0; i < 4U; i++) {
            bool cfm_i = ((effective_cfm & ((uint32_t)DP_CFM_BIT_TEMP_1 << i)) != 0U);
            if (force_13 || cfm_i || (act->temp_levels[i] != rep->temp_levels[i])) {
                dp_filter_push_value(out_plan, (uint8_t)(RO_DP_TEMP_LEVEL_1 + i), (int)act->temp_levels[i]);
                if (force_13 || cfm_i) {
                    out_plan->use_no_filter_flag = true;
                }
            }
        }

        if (out_plan->dp_count > start_cnt) {
            out_plan->reported_grp_mask |= DP_SHADOW_GRP_0X13;
            out_plan->is_urgent          = true;
        }
    }

    /* ---------------------------------------------------------------------- */
    /* 3. Nhóm 0x15 (4 mức lưu lượng nóng nhanh DP 109..112) -> Urgent Bypass */
    /* ---------------------------------------------------------------------- */
    if ((act->valid_grp_mask & DP_SHADOW_GRP_0X15) != 0U) {
        bool     force_15  = ((force_grps & DP_SHADOW_GRP_0X15) != 0U) ||
                             ((rep->valid_grp_mask & DP_SHADOW_GRP_0X15) == 0U);
        uint16_t start_cnt = out_plan->dp_count;

        for (size_t i = 0; i < 4U; i++) {
            bool cfm_i = ((effective_cfm & ((uint32_t)DP_CFM_BIT_VOL_1 << i)) != 0U);
            if (force_15 || cfm_i || (act->volume_levels[i] != rep->volume_levels[i])) {
                dp_filter_push_value(out_plan, (uint8_t)(RO_DP_VOLUME_LEVEL_1 + i), (int)act->volume_levels[i]);
                if (force_15 || cfm_i) {
                    out_plan->use_no_filter_flag = true;
                }
            }
        }

        if (out_plan->dp_count > start_cnt) {
            out_plan->reported_grp_mask |= DP_SHADOW_GRP_0X15;
            out_plan->is_urgent          = true;
        }
    }

    /* ---------------------------------------------------------------------- */
    /* 4. Nhóm 0x16 (Tuổi thọ lõi & Reset L1..4) -> Change-Only / Urgent Reset*/
    /* ---------------------------------------------------------------------- */
    if ((act->valid_grp_mask & DP_SHADOW_GRP_0X16) != 0U) {
        /* CẢNH BÁO ÁNH XẠ CHÉO TRÊN TUYA PLATFORM: L1->DP3/19, L2->DP5/17, L3->DP4/18, L4->DP6/20 */
        static const uint8_t s_life_dp_ids[4] = {
            RO_DP_FILTER_LIFE_1, RO_DP_FILTER_LIFE_2, RO_DP_FILTER_LIFE_3, RO_DP_FILTER_LIFE_4
        };
        static const uint8_t s_rst_dp_ids[4] = {
            RO_DP_RESET_FILTER_1, RO_DP_RESET_FILTER_2, RO_DP_RESET_FILTER_3, RO_DP_RESET_FILTER_4
        };

        bool     force_16  = ((force_grps & DP_SHADOW_GRP_0X16) != 0U) ||
                             ((rep->valid_grp_mask & DP_SHADOW_GRP_0X16) == 0U);
        uint16_t start_cnt = out_plan->dp_count;

        for (size_t i = 0; i < 4U; i++) {
            bool cfm_rst   = ((effective_cfm & ((uint32_t)DP_CFM_BIT_RESET_1 << i)) != 0U);
            bool reset_100 = (act->filter_life[i] == RO_FILTER_LIFE_MAX) &&
                             (act->filter_life[i] > rep->filter_life[i]);

            if (force_16 || cfm_rst || (act->filter_life[i] != rep->filter_life[i])) {
                dp_filter_push_value(out_plan, s_life_dp_ids[i], (int)act->filter_life[i]);
                if (force_16 || cfm_rst) {
                    dp_filter_push_bool(out_plan, s_rst_dp_ids[i], false);
                    out_plan->use_no_filter_flag = true;
                }
                if (force_16 || cfm_rst || reset_100) {
                    out_plan->is_urgent = true;
                }
            }
        }

        if (out_plan->dp_count > start_cnt) {
            out_plan->reported_grp_mask |= DP_SHADOW_GRP_0X16;
        }
    }

    /* ---------------------------------------------------------------------- */
    /* 5. Nhóm 0x14 (TDS) & 0x17 (Tổng nước) -> Deadband + Throttle + Trailing*/
    /* ---------------------------------------------------------------------- */
    bool has_14   = ((act->valid_grp_mask & DP_SHADOW_GRP_0X14) != 0U);
    bool has_17   = ((act->valid_grp_mask & DP_SHADOW_GRP_0X17) != 0U);
    bool force_14 = has_14 && (((force_grps & DP_SHADOW_GRP_0X14) != 0U) ||
                               ((rep->valid_grp_mask & DP_SHADOW_GRP_0X14) == 0U));
    bool force_17 = has_17 && (((force_grps & DP_SHADOW_GRP_0X17) != 0U) ||
                               ((rep->valid_grp_mask & DP_SHADOW_GRP_0X17) == 0U));

    uint16_t d_in              = has_14 ? dp_filter_abs_diff_u16(act->tds_in, rep->tds_in) : 0U;
    uint16_t d_out             = has_14 ? dp_filter_abs_diff_u16(act->tds_out, rep->tds_out) : 0U;
    bool     tds_any_diff      = has_14 && ((d_in > 0U) || (d_out > 0U));
    bool     tds_over_deadband = has_14 && ((d_in >= RO_TDS_DEADBAND_PPM) || (d_out >= RO_TDS_DEADBAND_PPM));
    bool     water_diff        = has_17 && (act->water_total != rep->water_total);

    /* Dùng phép trừ không dấu để an toàn tuyệt đối khi tick 32-bit tràn vòng (~49.7 ngày).
     * Chỉ bỏ qua cửa sổ Throttle lần đầu tiên nếu thực sự chưa từng báo cáo nhóm 0x14/0x17 nào. */
    bool never_telemetry = (shadow->last_telemetry_report_ms == 0U) &&
                           ((rep->valid_grp_mask & (DP_SHADOW_GRP_0X14 | DP_SHADOW_GRP_0X17)) == 0U);
    bool throttle_ok     = never_telemetry ||
                           ((uint32_t)(now_ms - shadow->last_telemetry_report_ms) >= RO_TELEMETRY_THROTTLE_MS);
    bool trailing_ok     = (shadow->last_tds_rx_ms != 0U) &&
                           ((uint32_t)(now_ms - shadow->last_tds_rx_ms) >= RO_INACTIVITY_FLUSH_MS);

    bool send_14 = force_14 || (tds_over_deadband && throttle_ok) || (tds_any_diff && trailing_ok);
    if (send_14) {
        dp_filter_push_value(out_plan, RO_DP_TDS_IN, (int)act->tds_in);
        dp_filter_push_value(out_plan, RO_DP_TDS_OUT, (int)act->tds_out);
        out_plan->reported_grp_mask  |= DP_SHADOW_GRP_0X14;
        out_plan->is_telemetry_batch  = true;

        if (force_14) {
            out_plan->is_urgent          = true;
            out_plan->use_no_filter_flag = true;
        } else if (!tds_over_deadband && trailing_ok) {
            out_plan->is_trailing_flush = true;
        }
    }

    /* Batch Coalescing: Gom 0x17 đi cùng 0x14 khi đủ điều kiện, hoặc đẩy theo chu kỳ Throttle/Trailing */
    bool send_17 = force_17 || (water_diff && (throttle_ok || trailing_ok || send_14));
    if (send_17) {
        dp_filter_push_value(out_plan, RO_DP_WATER_TOTAL, (int)act->water_total);
        out_plan->reported_grp_mask  |= DP_SHADOW_GRP_0X17;
        out_plan->is_telemetry_batch  = true;

        if (force_17) {
            out_plan->is_urgent          = true;
            out_plan->use_no_filter_flag = true;
        } else if (trailing_ok && !throttle_ok) {
            out_plan->is_trailing_flush = true;
        }
    }

    /* ---------------------------------------------------------------------- */
    /* 6. Lịch Eco (DP 104 - RAW) khi đang ép đồng bộ toàn phần               */
    /* ---------------------------------------------------------------------- */
    if (((act->valid_grp_mask & DP_SHADOW_GRP_ECO_104) != 0U) &&
        ((force_grps & DP_SHADOW_GRP_ECO_104) != 0U)) {
        out_plan->sync_eco_raw = true;
    }

    return (out_plan->dp_count > 0U) || out_plan->sync_eco_raw;
}

void dp_filter_record_uart_rx(uint8_t cmd, bool emitted_report)
{
    (void)cmd;
    s_filter_stats.uart_rx_cnt++;
    if (!emitted_report) {
        s_filter_stats.deadband_drop_cnt++;
    }
}

void dp_filter_record_cloud_tx(const dp_filter_plan_t *plan)
{
    s_filter_stats.cloud_tx_cnt++;
    if (plan != NULL) {
        if (plan->is_urgent) {
            s_filter_stats.urgent_bypass_cnt++;
        }
        if (plan->is_trailing_flush) {
            s_filter_stats.trailing_flush_cnt++;
        }
    }
}

void dp_filter_get_stats(dp_filter_stats_t *out_stats)
{
    if (out_stats == NULL) {
        return;
    }

    *out_stats = s_filter_stats;
    if ((out_stats->uart_rx_cnt > 0U) && (out_stats->uart_rx_cnt > out_stats->cloud_tx_cnt)) {
        uint32_t saved = out_stats->uart_rx_cnt - out_stats->cloud_tx_cnt;
        out_stats->saved_pct = (uint8_t)((saved * 100U) / out_stats->uart_rx_cnt);
    } else {
        out_stats->saved_pct = 0U;
    }
}
