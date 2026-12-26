#pragma once

/**
 * @file tuya_config.h
 * @brief Định nghĩa Product ID và giá trị giữ chỗ (placeholder) cho License TuyaOpen.
 *
 * CƠ CHẾ NẠP KHÓA AN TOÀN:
 *  - Thiết bị thực tế đọc UUID/AuthKey từ phân vùng Flash KV "tuya" qua tuya_authorize_read()
 *    (nạp một lần qua lệnh CLI: `auth <UUID> <AUTHKEY>`).
 *  - Khi debug nội bộ có thể tạo file cục bộ `tuya_config_secrets.h` (đã bị .gitignore chặn).
 *  - Các chuỗi "uuidxxxx..." bên dưới chỉ là giá trị dự phòng để không crash khi chip trắng.
 */

#include "app_config.h"

#if __has_include("tuya_config_secrets.h")
#include "tuya_config_secrets.h"
#endif

#ifndef TUYA_PRODUCT_ID
#define TUYA_PRODUCT_ID         RO_PRODUCT_ID
#endif

#ifndef TUYA_OPENSDK_UUID
#define TUYA_OPENSDK_UUID       "uuidxxxxxxxxxxxxxxxx"
#endif

#ifndef TUYA_OPENSDK_AUTHKEY
#define TUYA_OPENSDK_AUTHKEY    "keyxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
#endif
