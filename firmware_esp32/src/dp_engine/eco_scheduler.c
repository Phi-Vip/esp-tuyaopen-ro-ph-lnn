/**
 * @file eco_scheduler.c
 * @brief Triển khai bộ lập lịch Eco 6 byte (DP 104) lưu NVS và xử lý biên qua nửa đêm / cúp điện.
 */

#include "dp_engine/eco_scheduler.h"

#include <string.h>
#include "app_config.h"
#include "tal_kv.h"
#include "tal_log.h"
#include "tuya_bridge/tuya_time_sync.h"

/* Khóa NVS/KV bền vững cho cấu hình 6 byte & ngữ cảnh khôi phục sau cúp điện (không tự ý đổi tên key) */
#define KV_KEY_ECO_SCHED_RAW    "ro_eco_sched"
#define KV_KEY_ECO_RUNTIME_CTX  "ro_eco_ctx"

#define ECO_CTX_MAGIC           0x4543U /* "EC" */

/* Lưu ngữ cảnh vào NVS để sau khi cúp điện giữa đêm, ESP32 vẫn nhớ trạng thái trước khi ngủ
 * (pre_hot/pre_cold) và không tự tắt lại nếu người dùng đã bật thủ công trong cùng khung đó. */
typedef struct {
    uint16_t magic;
    uint8_t  in_window;
    uint8_t  pre_hot;
    uint8_t  pre_cold;
    uint8_t  manual_override;
    int32_t  window_day_id;
} eco_runtime_ctx_t;

static eco_sched_cfg_t   s_cfg;
static eco_schedule_cfg_t s_sched;
static eco_runtime_ctx_t s_ctx;
static bool              s_inited = false;

/* Mặc định khi máy mới xuất xưởng: tắt Eco (Enable=0) với khung mẫu 22:30 -> 06:00 cả tuần */
static const uint8_t s_default_raw[RO_ECO_SCHED_BYTES] = {
    0x00U, 22U, 30U, 6U, 0U, 0x7FU
};

/* Quy đổi ngày dương lịch (year>=1970, month 1..12, day 1..31) ra số ngày liên tục (Civil Days)
 * theo thuật toán Howard Hinnant — tính được chính xác ngày hôm qua xuyên qua đầu tháng / đầu năm
 * mà không phụ thuộc POSIX mktime hay trường tm_yday (vốn không có trong POSIX_TM_S của SDK). */
static int32_t eco_days_from_civil(int32_t y, uint32_t m, uint32_t d)
{
    y -= (m <= 2U) ? 1 : 0;
    const int32_t  era = (y >= 0 ? y : y - 399) / 400;
    const uint32_t yoe = (uint32_t)(y - era * 400);
    const uint32_t doy = (153U * (m + (m > 2U ? (uint32_t)-3 : 9U)) + 2U) / 5U + d - 1U;
    const uint32_t doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return era * 146097 + (int32_t)doe - 719468;
}

/* Chuyển POSIX tm_wday (0=CN, 1=T2..6=T7) sang vị trí bit trong Days_Mask (Bit 0=T2..Bit 6=CN) */
static uint8_t eco_wday_to_mask_bit(int tm_wday)
{
    if (tm_wday == 0) {
        return 6U;
    }
    if ((tm_wday >= 1) && (tm_wday <= 6)) {
        return (uint8_t)(tm_wday - 1);
    }
    return 0U;
}

static void eco_save_ctx_to_kv(void)
{
    s_ctx.magic = ECO_CTX_MAGIC;
    OPERATE_RET rt = tal_kv_set(KV_KEY_ECO_RUNTIME_CTX, (const uint8_t *)&s_ctx, sizeof(s_ctx));
    if (rt != OPRT_OK) {
        PR_WARN("[RO_USER | ECO] Luu ngu canh Eco vao NVS that bai (err=%d)", rt);
    }
}

static void eco_reset_ctx(bool persist)
{
    memset(&s_ctx, 0, sizeof(s_ctx));
    s_ctx.magic         = ECO_CTX_MAGIC;
    s_ctx.window_day_id = -1;
    if (persist) {
        eco_save_ctx_to_kv();
    }
}

static void eco_decode_raw(const uint8_t raw[RO_ECO_SCHED_BYTES], eco_schedule_cfg_t *out_cfg)
{
    out_cfg->enable     = raw[0];
    out_cfg->start_hour = raw[1];
    out_cfg->start_min  = raw[2];
    out_cfg->end_hour   = raw[3];
    out_cfg->end_min    = raw[4];
    out_cfg->days_mask  = raw[5];
}

static void eco_encode_raw(const eco_schedule_cfg_t *cfg, uint8_t out_raw[RO_ECO_SCHED_BYTES])
{
    out_raw[0] = cfg->enable;
    out_raw[1] = cfg->start_hour;
    out_raw[2] = cfg->start_min;
    out_raw[3] = cfg->end_hour;
    out_raw[4] = cfg->end_min;
    out_raw[5] = cfg->days_mask;
}

/* Đánh giá tại thời điểm `tm` có đang nằm trong khung giờ nghỉ Eco nào không;
 * nếu có, trả về `true` cùng `out_window_day_id` gắn với NGÀY BẮT ĐẦU của khung ngủ đó. */
static bool eco_eval_active_window(const POSIX_TM_S *tm, int32_t *out_window_day_id)
{
    if ((s_sched.enable == 0U) || (s_sched.days_mask == 0U)) {
        return false;
    }

    uint16_t start_m = (uint16_t)s_sched.start_hour * 60U + (uint16_t)s_sched.start_min;
    uint16_t end_m   = (uint16_t)s_sched.end_hour * 60U + (uint16_t)s_sched.end_min;
    if (start_m == end_m) {
        return false;
    }

    uint16_t now_m       = (uint16_t)tm->tm_hour * 60U + (uint16_t)tm->tm_min;
    int32_t  today_id    = eco_days_from_civil(tm->tm_year + 1900,
                                               (uint32_t)(tm->tm_mon + 1),
                                               (uint32_t)tm->tm_mday);
    uint8_t  today_bit   = eco_wday_to_mask_bit(tm->tm_wday);

    if (start_m < end_m) {
        /* Khung cùng ngày (VD 09:00 -> 17:00) */
        if (((s_sched.days_mask & (1U << today_bit)) != 0U) &&
            (now_m >= start_m) && (now_m < end_m)) {
            *out_window_day_id = today_id;
            return true;
        }
        return false;
    }

    /* KHÚC CUA QUA NỬA ĐÊM (start_m > end_m, VD 22:30 -> 06:00):
     * Tách làm 2 nửa để Days_Mask luôn bám đúng ngày BẮT ĐẦU giấc ngủ:
     *  - Nửa tối [start_m..23:59]: Kiểm tra bit thứ của HÔM NAY, ID = today_id.
     *  - Nửa sáng [00:00..end_m): Kiểm tra bit thứ của HÔM QUA, ID = today_id - 1. */
    if ((now_m >= start_m) && ((s_sched.days_mask & (1U << today_bit)) != 0U)) {
        *out_window_day_id = today_id;
        return true;
    }

    uint8_t yest_bit = (today_bit == 0U) ? 6U : (uint8_t)(today_bit - 1U);
    if ((now_m < end_m) && ((s_sched.days_mask & (1U << yest_bit)) != 0U)) {
        *out_window_day_id = today_id - 1;
        return true;
    }

    return false;
}

bool eco_sched_validate_raw(const uint8_t *raw, size_t len)
{
    if ((raw == NULL) || (len != RO_ECO_SCHED_BYTES)) {
        return false;
    }
    if ((raw[0] > 1U) || (raw[1] > 23U) || (raw[2] > 59U) ||
        (raw[3] > 23U) || (raw[4] > 59U) || ((raw[5] & 0x80U) != 0U)) {
        return false;
    }

    /* Khi bật lịch (Enable=1), bắt buộc phải chọn ít nhất 1 thứ và giờ bắt đầu != giờ kết thúc;
     * khi tắt lịch (Enable=0), chấp nhận cả khung 00:00-00:00 hoặc days_mask=0 từ App. */
    if (raw[0] == 1U) {
        uint16_t start_m = (uint16_t)raw[1] * 60U + (uint16_t)raw[2];
        uint16_t end_m   = (uint16_t)raw[3] * 60U + (uint16_t)raw[4];
        if ((raw[5] == 0U) || (start_m == end_m)) {
            return false;
        }
    }
    return true;
}

OPERATE_RET eco_sched_init(const eco_sched_cfg_t *cfg)
{
    if (cfg != NULL) {
        s_cfg = *cfg;
    } else {
        memset(&s_cfg, 0, sizeof(s_cfg));
    }

    eco_decode_raw(s_default_raw, &s_sched);
    eco_reset_ctx(false);

    /* Nạp cấu hình 6 byte gần nhất từ NVS (nếu đã lưu trước khi mất điện/reboot) */
    uint8_t *buf = NULL;
    size_t   len = 0U;
    if ((tal_kv_get(KV_KEY_ECO_SCHED_RAW, &buf, &len) == OPRT_OK) && (buf != NULL)) {
        if (eco_sched_validate_raw(buf, len)) {
            eco_decode_raw(buf, &s_sched);
        }
        tal_kv_free(buf);
    }

    /* Khôi phục ngữ cảnh phiên ngủ Eco trước cúp điện (nếu khớp kích thước struct hợp lệ) */
    buf = NULL;
    len = 0U;
    if ((tal_kv_get(KV_KEY_ECO_RUNTIME_CTX, &buf, &len) == OPRT_OK) && (buf != NULL)) {
        if (len == sizeof(eco_runtime_ctx_t)) {
            eco_runtime_ctx_t loaded;
            memcpy(&loaded, buf, sizeof(loaded));
            if (loaded.magic == ECO_CTX_MAGIC) {
                s_ctx = loaded;
            }
        }
        tal_kv_free(buf);
    }

    s_inited = true;
    PR_NOTICE("[RO_USER | ECO] Nap lich Eco tu NVS (Bat=%u, %02u:%02u->%02u:%02u, Ngay=0x%02X, DangNgu=%u)",
              (unsigned)s_sched.enable,
              (unsigned)s_sched.start_hour, (unsigned)s_sched.start_min,
              (unsigned)s_sched.end_hour, (unsigned)s_sched.end_min,
              (unsigned)s_sched.days_mask, (unsigned)s_ctx.in_window);
    return OPRT_OK;
}

OPERATE_RET eco_sched_update_raw(const uint8_t *raw, size_t len)
{
    if (!eco_sched_validate_raw(raw, len)) {
        return OPRT_INVALID_PARM;
    }

    eco_decode_raw(raw, &s_sched);
    OPERATE_RET rt = tal_kv_set(KV_KEY_ECO_SCHED_RAW, raw, RO_ECO_SCHED_BYTES);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | ECO] Loi luu lich DP 104 vao NVS (%s, err=%d)", KV_KEY_ECO_SCHED_RAW, rt);
        return rt;
    }

    /* Đặt lại trạng thái phiên để nếu lịch mới bao phủ ngay phút hiện tại thì áp dụng tức thì;
     * nếu người dùng vừa tắt lịch (Enable=0) thì kết thúc phiên sạch sẽ không ép bật/tắt thêm. */
    eco_reset_ctx(true);

    PR_NOTICE("[RO_USER | ECO] Da cap nhat lich moi (Bat=%u, %02u:%02u->%02u:%02u, Ngay=0x%02X)",
              (unsigned)s_sched.enable,
              (unsigned)s_sched.start_hour, (unsigned)s_sched.start_min,
              (unsigned)s_sched.end_hour, (unsigned)s_sched.end_min,
              (unsigned)s_sched.days_mask);
    return OPRT_OK;
}

void eco_sched_get_raw(uint8_t out_raw[RO_ECO_SCHED_BYTES])
{
    if (out_raw == NULL) {
        return;
    }
    eco_encode_raw(&s_sched, out_raw);
}

void eco_sched_notify_manual_override(void)
{
    if (!s_inited || (s_ctx.in_window == 0U)) {
        return;
    }
    if (s_ctx.manual_override == 0U) {
        s_ctx.manual_override = 1U;
        eco_save_ctx_to_kv();
        PR_NOTICE("[RO_USER | ECO] Ghi nhan nguoi dung thao tac thu cong trong gio ngu (ngay=%ld)",
                  (long)s_ctx.window_day_id);
    }
}

void eco_sched_tick(bool cur_hot, bool cur_cold, bool mcu_synced)
{
    if (!s_inited || !mcu_synced || (s_sched.enable == 0U)) {
        return;
    }

    POSIX_TM_S tm = {0};
    OPERATE_RET trt = (s_cfg.time_fn != NULL)
                      ? s_cfg.time_fn(&tm)
                      : tuya_time_sync_get_local(&tm);
    if (trt != OPRT_OK) {
        return;
    }

    /* Chốt chặn năm hợp lệ (year >= 2025): tuyệt đối không chạy lịch theo đồng hồ mặc định 1970 */
    int year = tm.tm_year + 1900;
    if ((year < ECO_SCHED_MIN_VALID_YEAR) ||
        (tm.tm_mon < 0) || (tm.tm_mon > 11) ||
        (tm.tm_mday < 1) || (tm.tm_mday > 31) ||
        (tm.tm_hour < 0) || (tm.tm_hour > 23) ||
        (tm.tm_min < 0) || (tm.tm_min > 59)) {
        return;
    }

    int32_t win_day_id = -1;
    bool now_in_win    = eco_eval_active_window(&tm, &win_day_id);

    if (now_in_win) {
        /* CHẶNG VÀO KHUNG NGỦ (chỉ kích hoạt 1 lần cho mỗi window_day_id kể cả khi cúp điện bật lại):
         * Nếu trước cúp điện chưa xử lý window_day_id này -> lưu lại trạng thái trước ngủ rồi tắt nóng/lạnh. */
        if ((s_ctx.in_window == 0U) || (s_ctx.window_day_id != win_day_id)) {
            s_ctx.in_window       = 1U;
            s_ctx.window_day_id   = win_day_id;
            s_ctx.pre_hot         = cur_hot ? 1U : 0U;
            s_ctx.pre_cold        = cur_cold ? 1U : 0U;
            s_ctx.manual_override = 0U;
            eco_save_ctx_to_kv();

            bool need_off_hot  = cur_hot;
            bool need_off_cold = cur_cold;
            PR_NOTICE("[RO_USER | ECO] Vao gio ngu -> tat nong/lanh (luu truoc ngu: nong=%u, lanh=%u)",
                      (unsigned)s_ctx.pre_hot, (unsigned)s_ctx.pre_cold);
            if ((need_off_hot || need_off_cold) && (s_cfg.apply_cb != NULL)) {
                s_cfg.apply_cb(need_off_hot, false, need_off_cold, false);
            }
        }
        return;
    }

    /* CHẶNG RA KHỎI KHUNG NGỦ (thức dậy):
     * Nếu trước đó đang trong khung ngủ và người dùng không can thiệp thủ công giữa đêm,
     * chỉ tự động bật lại đúng các khối trước khi ngủ vốn đang ON (pre_hot/pre_cold == 1). */
    if (s_ctx.in_window != 0U) {
        bool wake_hot  = ((s_ctx.manual_override == 0U) && (s_ctx.pre_hot != 0U) && !cur_hot);
        bool wake_cold = ((s_ctx.manual_override == 0U) && (s_ctx.pre_cold != 0U) && !cur_cold);

        PR_NOTICE("[RO_USER | ECO] Het gio ngu -> thuc day (thu_cong=%u, bat_lai_nong=%u, bat_lai_lanh=%u)",
                  (unsigned)s_ctx.manual_override,
                  (unsigned)wake_hot,
                  (unsigned)wake_cold);

        eco_reset_ctx(true);

        if ((wake_hot || wake_cold) && (s_cfg.apply_cb != NULL)) {
            s_cfg.apply_cb(wake_hot, true, wake_cold, true);
        }
    }
}

bool eco_sched_is_active_window(void)
{
    return (s_inited && (s_ctx.in_window != 0U));
}
