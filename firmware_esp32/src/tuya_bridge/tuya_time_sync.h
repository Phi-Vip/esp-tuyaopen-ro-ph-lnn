#pragma once

/**
 * @file tuya_time_sync.h
 * @brief Lớp bọc đồng bộ giờ địa phương Việt Nam (UTC+7) trên nền tal_time của TuyaOpen.
 */

#include <stdbool.h>
#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Thiết lập múi giờ mặc định (+07:00) cho toàn bộ phép tính giờ địa phương.
 */
OPERATE_RET tuya_time_sync_init(void);

/**
 * @brief Xử lý sự kiện TUYA_EVENT_TIMESTAMP_SYNC từ Cloud, khóa lại UTC+7 và ghi log xác nhận.
 */
void tuya_time_sync_on_cloud_sync(void);

/**
 * @brief Kiểm tra đồng hồ hệ thống đã được đồng bộ từ Cloud ít nhất 1 lần kể từ lúc boot chưa.
 */
bool tuya_time_sync_is_ready(void);

/**
 * @brief Lấy giờ địa phương hiện tại (UTC+7) sang cấu trúc POSIX_TM_S.
 *
 * @param[out] out_tm Con trỏ nhận dữ liệu thời gian.
 * @return OPRT_OK nếu đã đồng bộ hợp lệ, OPRT_COM_ERROR nếu chưa có giờ chuẩn từ Cloud.
 */
OPERATE_RET tuya_time_sync_get_local(POSIX_TM_S *out_tm);

#ifdef __cplusplus
}
#endif
