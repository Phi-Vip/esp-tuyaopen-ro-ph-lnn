/**
 * @file tuya_time_sync.c
 * @brief Triển khai đồng bộ giờ địa phương Việt Nam (UTC+7) phục vụ lịch Eco và dấu thời gian Offline.
 */

#include "tuya_bridge/tuya_time_sync.h"
#include "app_config.h"

#include "tal_api.h"
#include "tal_time_service.h"

static bool s_time_synced = false;

OPERATE_RET tuya_time_sync_init(void)
{
    OPERATE_RET rt = tal_time_set_time_zone(RO_TIME_ZONE_STR);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | TIME] Loi dat mui gio %s (err=%d)", RO_TIME_ZONE_STR, rt);
        return rt;
    }

    PR_INFO("[RO_USER | TIME] Da cai mui gio mac dinh: %s (VN)", RO_TIME_ZONE_STR);
    return OPRT_OK;
}

void tuya_time_sync_on_cloud_sync(void)
{
    /* Điểm ngoặt khóa múi giờ: Gói đồng bộ từ Tuya Cloud có thể ghi đè lại offset theo tài khoản/server,
     * nên phải kiểm tra và ép cứng lại về +25200 giây (+07:00) trước khi mở khóa cờ s_time_synced. */
    int tz_sec = 0;
    if ((tal_time_get_time_zone_seconds(&tz_sec) != OPRT_OK) || (tz_sec != RO_TIME_ZONE_SEC)) {
        (void)tal_time_set_time_zone_seconds(RO_TIME_ZONE_SEC);
    }

    s_time_synced = true;

    POSIX_TM_S local_tm = {0};
    if (tal_time_get_local_time_custom(0, &local_tm) == OPRT_OK) {
        PR_NOTICE("[RO_USER | TIME] Da dong bo gio VN (UTC+7): %04d-%02d-%02d %02d:%02d:%02d (Thu=%d)",
                  local_tm.tm_year + 1900,
                  local_tm.tm_mon + 1,
                  local_tm.tm_mday,
                  local_tm.tm_hour,
                  local_tm.tm_min,
                  local_tm.tm_sec,
                  local_tm.tm_wday);
    }
}

bool tuya_time_sync_is_ready(void)
{
    return s_time_synced;
}

/* Chốt chặn an toàn cho eco_scheduler (Phase 3): Nếu chưa đồng bộ giờ thực từ Cloud
 * thì trả lỗi ngay để tránh chạy nhầm lịch tắt nước nóng theo đồng hồ mặc định năm 1970. */
OPERATE_RET tuya_time_sync_get_local(POSIX_TM_S *out_tm)
{
    if (out_tm == NULL) {
        return OPRT_INVALID_PARM;
    }
    if (!s_time_synced) {
        return OPRT_COM_ERROR;
    }
    return tal_time_get_local_time_custom(0, out_tm);
}
