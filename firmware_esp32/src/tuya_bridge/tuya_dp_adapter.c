/**
 * @file tuya_dp_adapter.c
 * @brief Ánh xạ 2 chiều 26 DP Tuya <-> 6 nhóm khung 9 byte và vòng lặp `task_dp_engine` (Core 1, Prio 9).
 */

#include "tuya_bridge/tuya_dp_adapter.h"

#include <string.h>
#include "app_config.h"
#include "dp_engine/dp_confirm.h"
#include "dp_engine/eco_scheduler.h"
#include "freertos/idf_additions.h"
#include "tal_log.h"
#include "tal_system.h"
#include "tuya_iot_dp.h"

/* Các loại sự kiện đẩy vào s_app_evt_queue của task_dp_engine */
typedef enum {
    DP_APP_EVT_OBJ_CMD = 0,     /* Một phần tử dp_obj_t nhận từ Cloud/LAN/BLE (Core 0)     */
    DP_APP_EVT_RAW_ECO,         /* Lệnh Raw DP 104 (eco_schedule) nhận từ App (Core 0)     */
    DP_APP_EVT_CTRL_ROLLBACK,   /* Lệnh 0x12 hết 3 lần Retry -> hoàn tác trạng thái cũ     */
    DP_APP_EVT_SYNC_LOCAL_DPS   /* Vừa lên CLOUD_ONLINE -> báo DP 104 (NVS) lên Cloud/App  */
} dp_app_evt_type_t;

typedef struct {
    dp_app_evt_type_t type;
    union {
        struct {
            uint8_t      id;
            dp_prop_tp_t prop_tp;
            int32_t      val_int;
            bool         val_bool;
        } obj;
        struct {
            uint8_t  id;
            uint16_t len;
            uint8_t  data[RO_ECO_SCHED_BYTES];
        } raw;
        uart_tx_fail_info_t fail;
    } u;
} dp_app_evt_t;

static QueueHandle_t           s_mcu_rx_queue  = NULL;
static QueueHandle_t           s_app_evt_queue = NULL;
static TaskHandle_t            s_dp_task_hdl   = NULL;
static tuya_dp_adapter_stats_t s_stats;
static bool                    s_inited        = false;
static bool                    s_started       = false;
static ro_net_state_t          s_prev_net_state        = RO_NET_STATE_BLE_LOCAL_ONLY;
static uint8_t                 s_eco_waking_mask       = 0U; /* Bit 0=hot, Bit 1=cold */
static uint8_t                 s_force_sync_grp_mask   = 0U; /* Ép đẩy đủ 6 nhóm sau CLOUD_ONLINE */

static void tuya_dp_wake_task(void)
{
    if (s_dp_task_hdl != NULL) {
        (void)xTaskNotifyGive(s_dp_task_hdl);
    }
}

static bool tuya_dp_can_report_tuya(void)
{
    tuya_iot_client_t *client = tuya_net_mgr_get_client();
    return (client != NULL) && client->is_activated;
}

static void tuya_dp_report_objs(dp_obj_t *dps, uint16_t cnt, int flags)
{
    if ((dps == NULL) || (cnt == 0U) || !tuya_dp_can_report_tuya()) {
        return;
    }

    tuya_iot_client_t *client = tuya_net_mgr_get_client();
    /* BẪY SDK TUYAOPEN: `dp_rept_update()` mặc định lọc bỏ những DP trùng với giá trị đã cache
     * trong schema nội bộ. Với Confirm-State (đặc biệt khi Safety Override từ chối giữ nguyên
     * trạng thái cũ hoặc hoàn tác fail-fast), bắt buộc truyền `DP_REPT_NO_FILTER_FLAG` để ép đẩy
     * trạng thái thật lên App, tránh giao diện bị treo vòng xoay chờ. */
    int rt = tuya_iot_dp_obj_report(client, NULL, dps, cnt, flags);
    if (rt == OPRT_OK) {
        s_stats.cloud_reports_sent++;
        PR_INFO("[RO_USER | DP_CLOUD] Da day %u DP len Tuya OK (flags=0x%x)",
                (unsigned)cnt, (unsigned)flags);
    } else {
        s_stats.cloud_report_errors++;
        PR_WARN("[RO_USER | DP_ERR] Day OBJ DP len Cloud that bai (sl=%u, flags=0x%x, err=%d)",
                (unsigned)cnt, (unsigned)flags, rt);
    }
}

static void tuya_dp_report_eco_raw_now(void)
{
    if (!tuya_dp_can_report_tuya()) {
        return;
    }

    /* Dùng buffer byte thô có kích thước cố định để tránh VLA hay struct padding sai lệch
     * với flexible array member `dp_raw_t.data[0]`. */
    uint8_t raw_buf[sizeof(dp_raw_t) + RO_ECO_SCHED_BYTES];
    dp_raw_t *dp = (dp_raw_t *)raw_buf;
    dp->id  = RO_DP_ECO_SCHEDULE;
    dp->len = RO_ECO_SCHED_BYTES;
    eco_sched_get_raw(dp->data);

    tuya_iot_client_t *client = tuya_net_mgr_get_client();
    int rt = tuya_iot_dp_raw_report(client, NULL, dp, 5000U);
    if (rt == OPRT_OK) {
        s_stats.cloud_reports_sent++;
    } else {
        s_stats.cloud_report_errors++;
        PR_WARN("[RO_USER | DP_ERR] Day RAW DP 104 len Cloud that bai (err=%d)", rt);
    }
}

/* Báo cáo tập hợp con (hoặc toàn bộ 1 nhóm) từ bản sao trạng thái xác nhận theo mặt nạ bitmask */
static void tuya_dp_report_by_confirm_mask(uint32_t mask, const dp_confirmed_state_t *st, int flags)
{
    dp_obj_t dps[6];
    uint16_t cnt = 0U;

    if ((mask & DP_CFM_BIT_SWITCH_HOT) != 0U) {
        dps[cnt++] = (dp_obj_t){.id = RO_DP_SWITCH_HOT, .type = PROP_BOOL, .value = {.dp_bool = st->switch_hot}};
    }
    if ((mask & DP_CFM_BIT_SWITCH_COLD) != 0U) {
        dps[cnt++] = (dp_obj_t){.id = RO_DP_SWITCH_COLD, .type = PROP_BOOL, .value = {.dp_bool = st->switch_cold}};
    }
    if ((mask & DP_CFM_BIT_CHILD_LOCK) != 0U) {
        dps[cnt++] = (dp_obj_t){.id = RO_DP_CHILD_LOCK, .type = PROP_BOOL, .value = {.dp_bool = st->child_lock}};
    }
    if ((mask & DP_CFM_BIT_WASH) != 0U) {
        dps[cnt++] = (dp_obj_t){.id = RO_DP_WASH, .type = PROP_BOOL, .value = {.dp_bool = st->wash}};
    }
    if ((mask & DP_CFM_BIT_PH_LEVEL) != 0U) {
        dps[cnt++] = (dp_obj_t){.id = RO_DP_PH_POWER_LEVEL, .type = PROP_VALUE, .value = {.dp_value = st->ph_power_level}};
    }
    if (cnt > 0U) {
        tuya_dp_report_objs(dps, cnt, flags);
        cnt = 0U;
    }

    for (size_t i = 0; i < 4U; i++) {
        if ((mask & ((uint32_t)DP_CFM_BIT_TEMP_1 << i)) != 0U) {
            dps[cnt++] = (dp_obj_t){
                .id    = (uint8_t)(RO_DP_TEMP_LEVEL_1 + i),
                .type  = PROP_VALUE,
                .value = {.dp_value = st->temp_levels[i]}
            };
        }
    }
    if (cnt > 0U) {
        tuya_dp_report_objs(dps, cnt, flags);
        cnt = 0U;
    }

    for (size_t i = 0; i < 4U; i++) {
        if ((mask & ((uint32_t)DP_CFM_BIT_VOL_1 << i)) != 0U) {
            dps[cnt++] = (dp_obj_t){
                .id    = (uint8_t)(RO_DP_VOLUME_LEVEL_1 + i),
                .type  = PROP_VALUE,
                .value = {.dp_value = st->volume_levels[i]}
            };
        }
    }
    if (cnt > 0U) {
        tuya_dp_report_objs(dps, cnt, flags);
        cnt = 0U;
    }

    /* Bảng ánh xạ chéo 4 nút reset lõi trên Tuya Platform: L1->DP19, L2->DP17, L3->DP18, L4->DP20 */
    static const uint8_t s_reset_dp_ids[4] = {
        RO_DP_RESET_FILTER_1, RO_DP_RESET_FILTER_2, RO_DP_RESET_FILTER_3, RO_DP_RESET_FILTER_4
    };
    for (size_t i = 0; i < 4U; i++) {
        if ((mask & ((uint32_t)DP_CFM_BIT_RESET_1 << i)) != 0U) {
            dps[cnt++] = (dp_obj_t){.id = s_reset_dp_ids[i], .type = PROP_BOOL, .value = {.dp_bool = false}};
        }
    }
    if (cnt > 0U) {
        tuya_dp_report_objs(dps, cnt, flags);
    }
}

/* Bang ten DP doc nhanh tren log (dat trong Flash .rodata de khong ton SRAM) */
static inline const char *tuya_dp_short_name(uint8_t dp_id)
{
    switch (dp_id) {
    case RO_DP_SWITCH_HOT:     return "switch_hot";
    case RO_DP_SWITCH_COLD:    return "switch_cold";
    case RO_DP_CHILD_LOCK:     return "child_lock";
    case RO_DP_WASH:           return "wash";
    case RO_DP_PH_POWER_LEVEL: return "ph_level";
    case RO_DP_RESET_FILTER_1: return "rst_L1_PP";
    case RO_DP_RESET_FILTER_2: return "rst_L2_RO";
    case RO_DP_RESET_FILTER_3: return "rst_L3_CTO";
    case RO_DP_RESET_FILTER_4: return "rst_L4_CBPA";
    case RO_DP_TEMP_LEVEL_1:   return "temp_1";
    case RO_DP_TEMP_LEVEL_2:   return "temp_2";
    case RO_DP_TEMP_LEVEL_3:   return "temp_3";
    case RO_DP_TEMP_LEVEL_4:   return "temp_4";
    case RO_DP_VOLUME_LEVEL_1: return "vol_1";
    case RO_DP_VOLUME_LEVEL_2: return "vol_2";
    case RO_DP_VOLUME_LEVEL_3: return "vol_3";
    case RO_DP_VOLUME_LEVEL_4: return "vol_4";
    default:                   return "other";
    }
}

/* Đẩy lệnh 0x12 đi qua đúng luồng Confirm-State (cả từ App lẫn từ eco_scheduler) */
static void tuya_dp_dispatch_ctrl(uart_ctrl_subcmd_t sub_cmd, uint8_t d1, uint8_t d2)
{
    uint32_t cfm_bit = dp_confirm_bit_for_ctrl(sub_cmd, d1);
    dp_confirm_mark_pending(cfm_bit);

    PR_INFO("[RO_USER | DP_TX] Gui 0x12 xuong MCU (D0=0x%02X D1=%u D2=%u) -> cho xac nhan",
            (unsigned)sub_cmd, (unsigned)d1, (unsigned)d2);

    OPERATE_RET rt = uart_tx_enqueue_ctrl(sub_cmd, d1, d2);
    if (rt != OPRT_OK) {
        /* Hàng đợi TX đầy hoặc lỗi nội bộ -> hoàn tác ngay Shadow cũ để App không bị treo */
        dp_confirmed_state_t st;
        dp_confirm_clear_and_snapshot(cfm_bit, &st);
        tuya_dp_report_by_confirm_mask(cfm_bit, &st, DP_REPT_NO_FILTER_FLAG);
        PR_WARN("[RO_USER | DP_ERR] Hang doi TX day khi gui 0x%02X (err=%d) -> hoan tac UI",
                (unsigned)sub_cmd, rt);
    }
}

/* Đánh dấu nhóm vừa kết nối Cloud cần ép đẩy 1 lượt (kể cả trùng cache SDK) cho đủ 6 nhóm */
static uint8_t tuya_dp_grp_bit_for_cmd(uint8_t cmd)
{
    switch (cmd) {
    case UART_CMD_STATUS_GROUP1: return (1U << 0);
    case UART_CMD_TEMP_LEVELS:   return (1U << 1);
    case UART_CMD_TDS_VALUES:    return (1U << 2);
    case UART_CMD_VOL_LEVELS:    return (1U << 3);
    case UART_CMD_FILTER_LIFE:   return (1U << 4);
    case UART_CMD_WATER_TOTAL:   return (1U << 5);
    default:                     return 0U;
    }
}

/* Callback khi eco_scheduler đến giờ ngủ hoặc thức dậy */
static void tuya_dp_on_eco_apply(bool set_hot, bool hot_on, bool set_cold, bool cold_on)
{
    if (set_hot) {
        if (hot_on) {
            s_eco_waking_mask |= 0x01U;
        }
        tuya_dp_dispatch_ctrl(UART_CTRL_SWITCH_HOT, hot_on ? 1U : 0U, 0U);
    }
    if (set_cold) {
        if (cold_on) {
            s_eco_waking_mask |= 0x02U;
        }
        tuya_dp_dispatch_ctrl(UART_CTRL_SWITCH_COLD, cold_on ? 1U : 0U, 0U);
    }
}

/* Xử lý một khung nhóm trạng thái thật từ Main MCU -> cập nhật Cloud/App */
static void tuya_dp_handle_mcu_frame(const mcu_group_frame_t *frame)
{
    dp_confirmed_state_t prev;
    (void)dp_confirm_get_snapshot(&prev);

    uint32_t resolved = 0U;
    dp_confirmed_state_t st;
    if (dp_confirm_apply_mcu_frame(frame, &resolved, &st) != OPRT_OK) {
        return;
    }

    s_stats.mcu_frames_processed++;

    /* Nếu đang ở trong khung giờ ngủ Eco mà người dùng bấm bật nóng/lạnh trực tiếp trên
     * phím cảm ứng mặt máy (chuyển OFF->ON trong khi không phải lệnh thức từ Eco),
     * đánh dấu manual override để bộ lịch tôn trọng thao tác của người dùng. */
    if ((frame->cmd == UART_CMD_STATUS_GROUP1) && eco_sched_is_active_window()) {
        bool hot_manual  = (!prev.switch_hot && st.switch_hot && ((s_eco_waking_mask & 0x01U) == 0U));
        bool cold_manual = (!prev.switch_cold && st.switch_cold && ((s_eco_waking_mask & 0x02U) == 0U));
        if (hot_manual || cold_manual) {
            eco_sched_notify_manual_override();
        }
    }
    if (frame->cmd == UART_CMD_STATUS_GROUP1) {
        s_eco_waking_mask = 0U;
    }

    uint8_t grp_bit = tuya_dp_grp_bit_for_cmd(frame->cmd);
    if ((s_force_sync_grp_mask & grp_bit) != 0U) {
        s_force_sync_grp_mask &= (uint8_t)(~grp_bit);
    }

    /* Phase 3 chua bat bo loc Phase 4 -> dung DP_REPT_NO_FILTER_FLAG de moi thay doi tu MCU/Simulator
     * deu day thang len Cloud/LAN ma khong bi cache noi bo cua dp_schema.c chan nham. */
    int report_flags = DP_REPT_NO_FILTER_FLAG;

    switch (frame->cmd) {
    case UART_CMD_STATUS_GROUP1: { /* 0x11 -> DP 101, 21, 15, 30, 102, 23 */
        dp_obj_t dps[6] = {
            {.id = RO_DP_SWITCH_HOT,     .type = PROP_BOOL,   .value = {.dp_bool   = st.switch_hot}},
            {.id = RO_DP_SWITCH_COLD,    .type = PROP_BOOL,   .value = {.dp_bool   = st.switch_cold}},
            {.id = RO_DP_CHILD_LOCK,     .type = PROP_BOOL,   .value = {.dp_bool   = st.child_lock}},
            {.id = RO_DP_WASH,           .type = PROP_BOOL,   .value = {.dp_bool   = st.wash}},
            {.id = RO_DP_PH_POWER_LEVEL, .type = PROP_VALUE,  .value = {.dp_value  = st.ph_power_level}},
            {.id = RO_DP_FAULT,          .type = PROP_BITMAP, .value = {.dp_bitmap = st.fault_mask}}
        };
        tuya_dp_report_objs(dps, 6U, report_flags);
        PR_NOTICE("[RO_USER | DP_%s] %s 0x11 -> App (nong=%d, lanh=%d, khoa=%d, rua=%d, pH=%u, loi=0x%04X)",
                  (resolved != 0U) ? "OK" : "UP",
                  (resolved != 0U) ? "MCU xac nhan" : "MCU gui",
                  st.switch_hot ? 1 : 0, st.switch_cold ? 1 : 0,
                  st.child_lock ? 1 : 0, st.wash ? 1 : 0,
                  (unsigned)st.ph_power_level, (unsigned)st.fault_mask);
        break;
    }

    case UART_CMD_TEMP_LEVELS: { /* 0x13 -> DP 105..108 */
        dp_obj_t dps[4];
        for (size_t i = 0; i < 4U; i++) {
            dps[i] = (dp_obj_t){
                .id    = (uint8_t)(RO_DP_TEMP_LEVEL_1 + i),
                .type  = PROP_VALUE,
                .value = {.dp_value = st.temp_levels[i]}
            };
        }
        tuya_dp_report_objs(dps, 4U, report_flags);
        if (resolved != 0U) {
            PR_NOTICE("[RO_USER | DP_OK] MCU xac nhan 0x13 -> App (4 muc nhiet=[%u,%u,%u,%u] C)",
                      (unsigned)st.temp_levels[0], (unsigned)st.temp_levels[1],
                      (unsigned)st.temp_levels[2], (unsigned)st.temp_levels[3]);
        } else {
            PR_INFO("[RO_USER | DP_UP] MCU gui 0x13 -> App (4 muc nhiet=[%u,%u,%u,%u] C)",
                    (unsigned)st.temp_levels[0], (unsigned)st.temp_levels[1],
                    (unsigned)st.temp_levels[2], (unsigned)st.temp_levels[3]);
        }
        break;
    }

    case UART_CMD_TDS_VALUES: { /* 0x14 -> DP 2 (tds_in), DP 1 (tds_out) */
        dp_obj_t dps[2] = {
            {.id = RO_DP_TDS_IN,  .type = PROP_VALUE, .value = {.dp_value = st.tds_in}},
            {.id = RO_DP_TDS_OUT, .type = PROP_VALUE, .value = {.dp_value = st.tds_out}}
        };
        tuya_dp_report_objs(dps, 2U, report_flags);
        PR_INFO("[RO_USER | DP_UP] MCU gui 0x14 -> App (TDS vao=%u ppm, TDS ra=%u ppm)",
                (unsigned)st.tds_in, (unsigned)st.tds_out);
        break;
    }

    case UART_CMD_VOL_LEVELS: { /* 0x15 -> DP 109..112 */
        dp_obj_t dps[4];
        for (size_t i = 0; i < 4U; i++) {
            dps[i] = (dp_obj_t){
                .id    = (uint8_t)(RO_DP_VOLUME_LEVEL_1 + i),
                .type  = PROP_VALUE,
                .value = {.dp_value = st.volume_levels[i]}
            };
        }
        tuya_dp_report_objs(dps, 4U, report_flags);
        if (resolved != 0U) {
            PR_NOTICE("[RO_USER | DP_OK] MCU xac nhan 0x15 -> App (4 muc nuoc=[%u,%u,%u,%u] mL)",
                      (unsigned)st.volume_levels[0], (unsigned)st.volume_levels[1],
                      (unsigned)st.volume_levels[2], (unsigned)st.volume_levels[3]);
        } else {
            PR_INFO("[RO_USER | DP_UP] MCU gui 0x15 -> App (4 muc nuoc=[%u,%u,%u,%u] mL)",
                    (unsigned)st.volume_levels[0], (unsigned)st.volume_levels[1],
                    (unsigned)st.volume_levels[2], (unsigned)st.volume_levels[3]);
        }
        break;
    }

    case UART_CMD_FILTER_LIFE: { /* 0x16 -> DP 3, 5, 4, 6 + nhả cờ DP 19, 17, 18, 20 về false */
        /* CẢNH BÁO ÁNH XẠ CHÉO LÕI LỌC: D0=DP3(L1), D1=DP5(L2), D2=DP4(L3), D3=DP6(L4) */
        static const uint8_t s_life_dp_ids[4] = {
            RO_DP_FILTER_LIFE_1, RO_DP_FILTER_LIFE_2, RO_DP_FILTER_LIFE_3, RO_DP_FILTER_LIFE_4
        };
        dp_obj_t dps[4];
        for (size_t i = 0; i < 4U; i++) {
            dps[i] = (dp_obj_t){
                .id    = s_life_dp_ids[i],
                .type  = PROP_VALUE,
                .value = {.dp_value = st.filter_life[i]}
            };
        }
        tuya_dp_report_objs(dps, 4U, report_flags);

        if ((resolved & DP_CFM_MASK_GRP_0X16) != 0U) {
            tuya_dp_report_by_confirm_mask(resolved & DP_CFM_MASK_GRP_0X16, &st, DP_REPT_NO_FILTER_FLAG);
            PR_NOTICE("[RO_USER | DP_OK] MCU xac nhan 0x16 Reset loi -> nha nut ve false");
        } else {
            /* Dung tu 'pct' thay cho '%%' vi tkl_log_output() goi vsnprintf them 1 lan nua */
            PR_INFO("[RO_USER | DP_UP] MCU gui 0x16 -> App (L1=%u L2=%u L3=%u L4=%u pct)",
                    (unsigned)st.filter_life[0], (unsigned)st.filter_life[1],
                    (unsigned)st.filter_life[2], (unsigned)st.filter_life[3]);
        }
        break;
    }

    case UART_CMD_WATER_TOTAL: { /* 0x17 -> DP 9 */
        dp_obj_t dp = {.id = RO_DP_WATER_TOTAL, .type = PROP_VALUE, .value = {.dp_value = st.water_total}};
        tuya_dp_report_objs(&dp, 1U, report_flags);
        PR_INFO("[RO_USER | DP_UP] MCU gui 0x17 -> App (Tong nuoc=%u L)", (unsigned)st.water_total);
        break;
    }

    default:
        break;
    }
}

/* Xử lý lệnh Object DP chiều xuống từ Cloud/LAN/BLE trên Core 1 */
static void tuya_dp_handle_app_obj_evt(const dp_app_evt_t *evt)
{
    uint8_t  dp_id = evt->u.obj.id;
    int32_t  ival  = evt->u.obj.val_int;
    bool     bval  = evt->u.obj.val_bool;

    dp_confirmed_state_t st;
    (void)dp_confirm_get_snapshot(&st);

    PR_INFO("[RO_USER | DP_RX] Xu ly DP %u (%s) | val=%ld bool=%d",
            (unsigned)dp_id, tuya_dp_short_name(dp_id), (long)ival, bval ? 1 : 0);

    /* Xử lý 4 mức nhiệt nóng nhanh (DP 105..108): 40..95°C, bước 5 */
    if ((dp_id >= RO_DP_TEMP_LEVEL_1) && (dp_id <= RO_DP_TEMP_LEVEL_4)) {
        uint8_t lvl_idx = (uint8_t)(dp_id - RO_DP_TEMP_LEVEL_1);
        if ((evt->u.obj.prop_tp != PROP_VALUE) ||
            (ival < (int32_t)RO_TEMP_LEVEL_MIN) ||
            (ival > (int32_t)RO_TEMP_LEVEL_MAX) ||
            ((ival % (int32_t)RO_TEMP_LEVEL_STEP) != 0)) {
            s_stats.app_cmds_rejected++;
            PR_WARN("[RO_USER | DP_ERR] Tu choi DP %u nhiet=%ld (hop le 40..95 buoc 5) -> giu %u C",
                    (unsigned)dp_id, (long)ival, (unsigned)st.temp_levels[lvl_idx]);
            tuya_dp_report_by_confirm_mask((uint32_t)DP_CFM_BIT_TEMP_1 << lvl_idx, &st, DP_REPT_NO_FILTER_FLAG);
            return;
        }
        tuya_dp_dispatch_ctrl(UART_CTRL_TEMP_LEVEL, (uint8_t)(lvl_idx + 1U), (uint8_t)ival);
        return;
    }

    /* Xử lý 4 mức lưu lượng nóng nhanh (DP 109..112): 150..1000 mL, bước 50 -> D2 = mL / 10 */
    if ((dp_id >= RO_DP_VOLUME_LEVEL_1) && (dp_id <= RO_DP_VOLUME_LEVEL_4)) {
        uint8_t lvl_idx = (uint8_t)(dp_id - RO_DP_VOLUME_LEVEL_1);
        if ((evt->u.obj.prop_tp != PROP_VALUE) ||
            (ival < (int32_t)RO_VOLUME_LEVEL_MIN) ||
            (ival > (int32_t)RO_VOLUME_LEVEL_MAX) ||
            ((ival % (int32_t)RO_VOLUME_LEVEL_STEP) != 0)) {
            s_stats.app_cmds_rejected++;
            PR_WARN("[RO_USER | DP_ERR] Tu choi DP %u luong=%ld (hop le 150..1000 buoc 50) -> giu %u mL",
                    (unsigned)dp_id, (long)ival, (unsigned)st.volume_levels[lvl_idx]);
            tuya_dp_report_by_confirm_mask((uint32_t)DP_CFM_BIT_VOL_1 << lvl_idx, &st, DP_REPT_NO_FILTER_FLAG);
            return;
        }
        tuya_dp_dispatch_ctrl(UART_CTRL_VOL_LEVEL, (uint8_t)(lvl_idx + 1U),
                              (uint8_t)(ival / (int32_t)RO_VOLUME_UART_SCALE));
        return;
    }

    switch (dp_id) {
    case RO_DP_SWITCH_HOT:
        if (evt->u.obj.prop_tp == PROP_BOOL) {
            eco_sched_notify_manual_override();
            tuya_dp_dispatch_ctrl(UART_CTRL_SWITCH_HOT, bval ? 1U : 0U, 0U);
        }
        break;

    case RO_DP_SWITCH_COLD:
        if (evt->u.obj.prop_tp == PROP_BOOL) {
            eco_sched_notify_manual_override();
            tuya_dp_dispatch_ctrl(UART_CTRL_SWITCH_COLD, bval ? 1U : 0U, 0U);
        }
        break;

    case RO_DP_CHILD_LOCK:
        if (evt->u.obj.prop_tp == PROP_BOOL) {
            tuya_dp_dispatch_ctrl(UART_CTRL_CHILD_LOCK, bval ? 1U : 0U, 0U);
        }
        break;

    case RO_DP_WASH:
        if (evt->u.obj.prop_tp == PROP_BOOL) {
            tuya_dp_dispatch_ctrl(UART_CTRL_WASH, bval ? 1U : 0U, 0U);
        }
        break;

    case RO_DP_PH_POWER_LEVEL:
        if ((evt->u.obj.prop_tp != PROP_VALUE) ||
            (ival < (int32_t)RO_PH_LEVEL_MIN) ||
            (ival > (int32_t)RO_PH_LEVEL_MAX)) {
            s_stats.app_cmds_rejected++;
            PR_WARN("[RO_USER | DP_ERR] Tu choi DP 102 pH=%ld (hop le 1..6) -> giu cap %u",
                    (long)ival, (unsigned)st.ph_power_level);
            tuya_dp_report_by_confirm_mask(DP_CFM_BIT_PH_LEVEL, &st, DP_REPT_NO_FILTER_FLAG);
            return;
        }
        tuya_dp_dispatch_ctrl(UART_CTRL_PH_POWER_LEVEL, (uint8_t)ival, 0U);
        break;

    /* Bảng ánh xạ chéo 4 nút reset lõi lọc: DP 19->L1, DP 17->L2, DP 18->L3, DP 20->L4 */
    case RO_DP_RESET_FILTER_1: /* L1 PP */
    case RO_DP_RESET_FILTER_2: /* L2 RO */
    case RO_DP_RESET_FILTER_3: /* L3 CTO */
    case RO_DP_RESET_FILTER_4: /* L4 CBPA */
        if (evt->u.obj.prop_tp == PROP_BOOL) {
            uint8_t core_idx = (dp_id == RO_DP_RESET_FILTER_1) ? 1U :
                               (dp_id == RO_DP_RESET_FILTER_2) ? 2U :
                               (dp_id == RO_DP_RESET_FILTER_3) ? 3U : 4U;
            if (bval) {
                tuya_dp_dispatch_ctrl(UART_CTRL_RESET_FILTER, core_idx, 0U);
            } else {
                /* Nút nhấn chỉ kích hoạt khi true; nếu App gửi false thì chốt nhả về false */
                tuya_dp_report_by_confirm_mask((uint32_t)DP_CFM_BIT_RESET_1 << (core_idx - 1U),
                                               &st, DP_REPT_NO_FILTER_FLAG);
            }
        }
        break;

    default:
        s_stats.app_cmds_rejected++;
        PR_WARN("[RO_USER | DP_ERR] Bo qua DP %u (khong ho tro hoac chi doc RO)", (unsigned)dp_id);
        break;
    }
}

static void tuya_dp_handle_app_evt(const dp_app_evt_t *evt)
{
    switch (evt->type) {
    case DP_APP_EVT_OBJ_CMD:
        tuya_dp_handle_app_obj_evt(evt);
        break;

    case DP_APP_EVT_RAW_ECO:
        if (evt->u.raw.id == RO_DP_ECO_SCHEDULE) {
            if (eco_sched_update_raw(evt->u.raw.data, evt->u.raw.len) != OPRT_OK) {
                s_stats.app_cmds_rejected++;
                PR_WARN("[RO_USER | DP_ERR] Tu choi lich Eco DP 104 sai dinh dang (len=%u)", (unsigned)evt->u.raw.len);
            }
            /* Luôn xác nhận lại cấu hình thật đang giữ trong NVS (chỉ chạy nội bộ trên ESP32) */
            tuya_dp_report_eco_raw_now();
        }
        break;

    case DP_APP_EVT_CTRL_ROLLBACK: {
        s_stats.fail_fast_rollbacks++;
        uint32_t fail_bit = dp_confirm_bit_for_ctrl((uart_ctrl_subcmd_t)evt->u.fail.d0, evt->u.fail.d1);
        dp_confirmed_state_t st;
        dp_confirm_clear_and_snapshot(fail_bit, &st);
        if (fail_bit != DP_CFM_BIT_NONE) {
            tuya_dp_report_by_confirm_mask(fail_bit, &st, DP_REPT_NO_FILTER_FLAG);
        }
        PR_WARN("[RO_USER | DP_ERR] Huy lenh (D0=0x%02X D1=%u) sau %u lan Retry -> da hoan tac UI ve trang thai cu",
                (unsigned)evt->u.fail.d0, (unsigned)evt->u.fail.d1,
                (unsigned)evt->u.fail.retries_attempted);
        break;
    }

    case DP_APP_EVT_SYNC_LOCAL_DPS: {
        /* Đánh dấu toàn bộ 6 nhóm cần Force-Report khi 0x22 (D0=0x00) trả về sau reconnect */
        s_force_sync_grp_mask = 0x3FU;
        dp_confirmed_state_t st;
        if (dp_confirm_get_snapshot(&st) == OPRT_OK) {
            tuya_dp_report_by_confirm_mask(DP_CFM_MASK_GRP_0X16, &st, DP_REPT_NO_FILTER_FLAG);
        }
        tuya_dp_report_eco_raw_now();
        break;
    }

    default:
        break;
    }
}

bool tuya_dp_adapter_step_once(uint32_t wait_ms)
{
    static uint32_t s_last_eco_tick_ms = 0U;
    bool            handled_any        = false;
    bool            progressed         = true;

    while (progressed) {
        progressed = false;

        mcu_group_frame_t rx_frame;
        if ((s_mcu_rx_queue != NULL) && (xQueueReceive(s_mcu_rx_queue, &rx_frame, 0U) == pdTRUE)) {
            tuya_dp_handle_mcu_frame(&rx_frame);
            progressed  = true;
            handled_any = true;
        }

        dp_app_evt_t app_evt;
        if ((s_app_evt_queue != NULL) && (xQueueReceive(s_app_evt_queue, &app_evt, 0U) == pdTRUE)) {
            tuya_dp_handle_app_evt(&app_evt);
            progressed  = true;
            handled_any = true;
        }
    }

    uint32_t now_ms = (uint32_t)tal_system_get_millisecond();
    if ((now_ms - s_last_eco_tick_ms) >= RO_SYS_MON_PERIOD_MS) {
        s_last_eco_tick_ms = now_ms;
        dp_confirmed_state_t st;
        if (dp_confirm_get_snapshot(&st) == OPRT_OK) {
            eco_sched_tick(st.switch_hot, st.switch_cold, st.has_group_0x11);
        }
    }

    if (wait_ms > 0U) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
    }
    return handled_any;
}

static void task_dp_engine(void *arg)
{
    (void)arg;

    PR_NOTICE("[RO_USER | DP] Khoi chay task_dp_engine tren Core %d (prio=%u)",
              (int)xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    for (;;) {
        (void)tuya_dp_adapter_step_once(RO_SYS_MON_PERIOD_MS);
    }
}

OPERATE_RET tuya_dp_adapter_init(void)
{
    if (s_inited) {
        return OPRT_OK;
    }

    OPERATE_RET rt = dp_confirm_init();
    if (rt != OPRT_OK) {
        return rt;
    }

    rt = eco_sched_init(&(eco_sched_cfg_t){
        .apply_cb = tuya_dp_on_eco_apply,
        .time_fn  = NULL,
    });
    if (rt != OPRT_OK) {
        return rt;
    }

    s_mcu_rx_queue  = xQueueCreate(TUYA_DP_MCU_RX_QUEUE_LEN, sizeof(mcu_group_frame_t));
    s_app_evt_queue = xQueueCreate(TUYA_DP_APP_EVT_QUEUE_LEN, sizeof(dp_app_evt_t));
    if ((s_mcu_rx_queue == NULL) || (s_app_evt_queue == NULL)) {
        PR_ERR("[RO_USER | DP] Tao hang doi Queue DP that bai!");
        return OPRT_MALLOC_FAILED;
    }

    memset(&s_stats, 0, sizeof(s_stats));
    s_prev_net_state      = RO_NET_STATE_BLE_LOCAL_ONLY;
    s_eco_waking_mask     = 0U;
    s_force_sync_grp_mask = 0U;
    s_inited              = true;

    PR_INFO("[RO_USER | DP] Khoi tao DP Adapter OK (mcu_q=%u, app_q=%u)",
            (unsigned)TUYA_DP_MCU_RX_QUEUE_LEN, (unsigned)TUYA_DP_APP_EVT_QUEUE_LEN);
    return OPRT_OK;
}

OPERATE_RET tuya_dp_adapter_start(void)
{
    if (!s_inited) {
        return OPRT_COM_ERROR;
    }
    if (s_started) {
        return OPRT_OK;
    }

    BaseType_t xret = xTaskCreatePinnedToCore(task_dp_engine,
                                              "task_dp_engine",
                                              RO_TASK_DP_ENGINE_STACK_BYTES,
                                              NULL,
                                              RO_TASK_DP_ENGINE_PRIO,
                                              &s_dp_task_hdl,
                                              RO_CORE_APP);
    if (xret != pdPASS) {
        PR_ERR("[RO_USER | DP] Tao task_dp_engine tren Core %d that bai!", RO_CORE_APP);
        return OPRT_MALLOC_FAILED;
    }

    s_started = true;
    return OPRT_OK;
}

QueueHandle_t tuya_dp_adapter_get_mcu_rx_queue(void)
{
    return s_mcu_rx_queue;
}

void tuya_dp_adapter_wake(void)
{
    tuya_dp_wake_task();
}

/* CẢNH BÁO ĐA LUỒNG (CORE 0 -> CORE 1):
 * Chạy trên ngữ cảnh tuya_net_event_handler (Core 0): bắt buộc sao chép giá trị ngay vào
 * Queue với timeout = 0, tuyệt đối không giữ con trỏ dpobj/dpraw hay chờ ACK UART tại đây. */
void tuya_dp_adapter_on_tuya_obj_rx(const dp_obj_recv_t *dpobj)
{
    if (!s_inited || (s_app_evt_queue == NULL) || (dpobj == NULL)) {
        return;
    }

    for (uint16_t i = 0U; i < dpobj->dpscnt; i++) {
        dp_app_evt_t evt = {0};
        evt.type          = DP_APP_EVT_OBJ_CMD;
        evt.u.obj.id      = dpobj->dps[i].id;
        evt.u.obj.prop_tp = dpobj->dps[i].type;

        if (dpobj->dps[i].type == PROP_BOOL) {
            evt.u.obj.val_bool = dpobj->dps[i].value.dp_bool;
        } else if (dpobj->dps[i].type == PROP_VALUE) {
            evt.u.obj.val_int = (int32_t)dpobj->dps[i].value.dp_value;
        } else if (dpobj->dps[i].type == PROP_ENUM) {
            evt.u.obj.val_int = (int32_t)dpobj->dps[i].value.dp_enum;
        }

        if (xQueueSend(s_app_evt_queue, &evt, 0U) == pdTRUE) {
            s_stats.app_cmds_received++;
        } else {
            s_stats.app_cmds_rejected++;
            PR_WARN("[RO_USER | DP_ERR] Hang doi app_evt_queue day -> roi DP %u", (unsigned)evt.u.obj.id);
        }
    }
    tuya_dp_wake_task();
}

void tuya_dp_adapter_on_tuya_raw_rx(const dp_raw_recv_t *dpraw)
{
    if (!s_inited || (s_app_evt_queue == NULL) || (dpraw == NULL)) {
        return;
    }

    dp_app_evt_t evt = {0};
    evt.type       = DP_APP_EVT_RAW_ECO;
    evt.u.raw.id   = dpraw->dp.id;
    evt.u.raw.len  = dpraw->dp.len;
    if (dpraw->dp.len == RO_ECO_SCHED_BYTES) {
        memcpy(evt.u.raw.data, dpraw->dp.data, RO_ECO_SCHED_BYTES);
    }

    if (xQueueSend(s_app_evt_queue, &evt, 0U) == pdTRUE) {
        s_stats.app_cmds_received++;
        tuya_dp_wake_task();
    } else {
        s_stats.app_cmds_rejected++;
        PR_WARN("[RO_USER | DP_ERR] Hang doi app_evt_queue day -> roi RAW DP %u", (unsigned)dpraw->dp.id);
    }
}

void tuya_dp_adapter_on_ctrl_fail_rollback(const uart_tx_fail_info_t *info)
{
    if (!s_inited || (s_app_evt_queue == NULL) || (info == NULL)) {
        return;
    }

    dp_app_evt_t evt = {0};
    evt.type   = DP_APP_EVT_CTRL_ROLLBACK;
    evt.u.fail = *info;

    if (xQueueSend(s_app_evt_queue, &evt, 0U) == pdTRUE) {
        tuya_dp_wake_task();
    } else {
        PR_WARN("[RO_USER | DP_ERR] Hang doi app_evt_queue day -> loi hoan tac D0=0x%02X",
                (unsigned)info->d0);
    }
}

void tuya_dp_adapter_on_net_state_change(ro_net_state_t new_state)
{
    if (!s_inited || (s_app_evt_queue == NULL)) {
        return;
    }

    bool rising_online = (s_prev_net_state != RO_NET_STATE_CLOUD_ONLINE) &&
                         (new_state == RO_NET_STATE_CLOUD_ONLINE);
    s_prev_net_state = new_state;

    if (rising_online) {
        dp_app_evt_t evt = {.type = DP_APP_EVT_SYNC_LOCAL_DPS};
        if (xQueueSend(s_app_evt_queue, &evt, 0U) == pdTRUE) {
            tuya_dp_wake_task();
        }
    }
}

OPERATE_RET tuya_dp_adapter_get_stats(tuya_dp_adapter_stats_t *out_stats)
{
    if (out_stats == NULL) {
        return OPRT_INVALID_PARM;
    }
    *out_stats = s_stats;
    return OPRT_OK;
}

TaskHandle_t tuya_dp_adapter_get_task_handle(void)
{
    return s_dp_task_hdl;
}
