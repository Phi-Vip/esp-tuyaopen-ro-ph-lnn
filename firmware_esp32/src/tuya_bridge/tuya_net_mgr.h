#pragma once

/**
 * @file tuya_net_mgr.h
 * @brief Quản lý vòng đời kết nối mạng TuyaOpen, chế độ ghép nối (BLE/AP, khóa tắt EZ) và đồng bộ LED.
 */

#include <stdbool.h>
#include <stdint.h>
#include "tuya_cloud_types.h"
#include "tuya_iot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Máy trạng thái mạng 5 cấp (tách biệt rõ rớt Internet WAN với rớt Router Wi-Fi) */
typedef enum {
    RO_NET_STATE_PAIRING_BLE = 0,     /* Chờ ghép nối BLE Auto-Discovery + dự phòng AP       */
    RO_NET_STATE_PAIRING_AP,          /* Ép chạy riêng AP Hotspot (SmartLife-XXXX)           */
    RO_NET_STATE_WIFI_NO_CLOUD,       /* Đã nối Router Wi-Fi (LAN v3.5 vẫn chạy), mất MQTT   */
    RO_NET_STATE_CLOUD_ONLINE,        /* Đã kết nối Tuya Cloud MQTT (8883) ổn định           */
    RO_NET_STATE_BLE_LOCAL_ONLY       /* Mất Router Wi-Fi hoàn toàn (vẫn giữ nguyên NVS cũ)  */
} ro_net_state_t;

typedef enum {
    RO_PAIR_MODE_BLE_COMBO = 0,       /* Ưu tiên BLE Auto-Discovery kèm AP dự phòng (mặc định)*/
    RO_PAIR_MODE_AP_ONLY              /* Chỉ mở AP Hotspot (tắt quảng bá BLE netcfg)          */
} ro_pair_mode_t;

/**
 * @brief Callback thông báo mỗi khi máy trạng thái mạng chuyển trạng thái.
 */
typedef void (*ro_net_state_cb_t)(ro_net_state_t new_state);

/**
 * @brief Nạp License, đăng ký OTA hooks, khởi tạo tuya_iot_init và netmgr (chạy ở bước setup Core 0).
 *
 * @param[in] state_cb Callback tùy chọn cho tầng nghiệp vụ (Phase 3/5), hoặc truyền NULL.
 * @return OPRT_OK nếu thành công, mã lỗi nếu thất bại.
 */
OPERATE_RET tuya_net_mgr_init(ro_net_state_cb_t state_cb);

/**
 * @brief Bắt đầu tiến trình kết nối mạng / chờ ghép nối của TuyaOpen client.
 */
OPERATE_RET tuya_net_mgr_start(void);

/**
 * @brief Thực thi một nhịp xử lý sự kiện/MQTT/LAN của TuyaOpen (CHỈ gọi từ task_tuya_iot trên Core 0).
 */
void tuya_net_mgr_yield(void);

/**
 * @brief Yêu cầu xóa cấu hình Wi-Fi để ghép nối lại một cách bất đồng bộ (an toàn khi gọi từ Timer/Core 1).
 *
 * @param[in] mode Chế độ ghép nối mong muốn sau khi reset (BLE Combo hoặc AP-Only).
 */
OPERATE_RET tuya_net_mgr_request_reset(ro_pair_mode_t mode);

/**
 * @brief Quét kiểm tra liên kết Wi-Fi định kỳ khi đang mất Cloud (gọi an toàn từ task_sys_mon Core 1).
 */
void tuya_net_mgr_poll_link_status(void);

/**
 * @brief Đọc trạng thái mạng hiện tại.
 */
ro_net_state_t tuya_net_mgr_get_state(void);

/**
 * @brief Đổi mã enum trạng thái mạng sang chuỗi tên dễ đọc phục vụ ghi log.
 */
const char *tuya_net_mgr_state_str(ro_net_state_t state);

/**
 * @brief Kiểm tra liên kết Wi-Fi nội bộ hiện có đang thông hay không (phục vụ LAN v3.5).
 */
bool tuya_net_mgr_is_wifi_up(void);

/**
 * @brief Kiểm tra kết nối MQTT tới Tuya Cloud hiện có đang Online hay không.
 */
bool tuya_net_mgr_is_cloud_online(void);

/**
 * @brief Kiểm tra có ít nhất 1 phiên LAN v3.5 (AES-128-GCM, TCP 6668) đang kết nối với App hay không.
 */
bool tuya_net_mgr_is_lan_connected(void);

/**
 * @brief Đọc số lượng phiên khách App đang kết nối qua kênh LAN v3.5.
 */
uint32_t tuya_net_mgr_get_lan_client_count(void);

/**
 * @brief Kiểm tra kênh điều khiển cục bộ BLE Local (ENABLE_BT_CTRL) hiện có đang kết nối hay không.
 */
bool tuya_net_mgr_is_ble_connected(void);

/**
 * @brief Truy xuất con trỏ tuya_iot_client_t nội bộ (chỉ dùng bên trong lớp tuya_bridge/).
 */
tuya_iot_client_t *tuya_net_mgr_get_client(void);

#ifdef __cplusplus
}
#endif
