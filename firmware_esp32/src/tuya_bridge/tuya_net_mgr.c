/**
 * @file tuya_net_mgr.c
 * @brief Triển khai quản lý mạng TuyaOpen, ghép nối BLE/AP (tắt cứng EZ Mode) và đồng bộ LED GPIO2.
 */

#include "tuya_bridge/tuya_net_mgr.h"
#include "tuya_bridge/tuya_dp_adapter.h"
#include "tuya_bridge/tuya_time_sync.h"
#include "hal/hal_board.h"
#include "app_config.h"
#include "tuya_config.h"

#include <string.h>
#include "cJSON.h"
#include "netmgr.h"
#include "netconn_wifi.h"
#include "tal_api.h"
#include "tal_ota.h"
#include "tkl_ota.h"
#include "tuya_authorize.h"
#include "tuya_iot_dp.h"
#include "tuya_lan.h"
#include "tuya_protocol.h"
#if defined(ENABLE_BT_CTRL) && (ENABLE_BT_CTRL == 1)
#include "ble_mgr.h"
#endif

/* Khóa cứng biên dịch: TuyaOpen bắt buộc bật giao thức LAN v3.5 (AES-128-GCM),
 * không cho phép hạ cấp xuống LAN v3.3 cũ trên sản phẩm thương mại. */
#if !defined(TUYA_LPV35)
#error "Yeu cau SDK TuyaOpen bat giao thuc LAN v3.5 (TUYA_LPV35)"
#endif

/* Khóa KV lưu cờ yêu cầu mở riêng AP Mode xuyên qua lần reboot của tuya_iot_reset() */
#define KV_KEY_AP_ONLY_BOOT "ro_pair_ap"

static tuya_iot_client_t  s_client;
static tuya_iot_license_t s_license;
static ro_net_state_t     s_net_state   = RO_NET_STATE_BLE_LOCAL_ONLY;
static ro_pair_mode_t     s_pair_mode   = RO_PAIR_MODE_BLE_COMBO;
static ro_net_state_cb_t  s_state_cb    = NULL;
static bool               s_state_synced = false;
static bool               s_cloud_up    = false;
static bool               s_inited      = false;

static const TAL_OTA_CBS_T s_ota_cbs = {
    .start_notify = tkl_ota_start_notify,
    .data_process = tkl_ota_data_process,
    .end_notify   = tkl_ota_end_notify,
};

/* Điểm tập trung duy nhất cập nhật trạng thái mạng -> điều khiển LED GPIO2 & báo cho tầng trên */
static void tuya_net_set_state(ro_net_state_t new_state)
{
    /* Cờ s_state_synced đảm bảo lần gán đầu tiên sau boot luôn cập nhật LED dù trùng giá trị khởi tạo */
    if (s_state_synced && (s_net_state == new_state)) {
        return;
    }
    s_net_state    = new_state;
    s_state_synced = true;

    switch (new_state) {
    case RO_NET_STATE_PAIRING_BLE:
        hal_board_set_led_pattern(HAL_LED_PATTERN_BLE_PAIR);
        break;
    case RO_NET_STATE_PAIRING_AP:
        hal_board_set_led_pattern(HAL_LED_PATTERN_AP_PAIR);
        break;
    case RO_NET_STATE_WIFI_NO_CLOUD:
        hal_board_set_led_pattern(HAL_LED_PATTERN_WIFI_NO_CLOUD);
        break;
    case RO_NET_STATE_CLOUD_ONLINE:
        hal_board_set_led_pattern(HAL_LED_PATTERN_CLOUD_ONLINE);
        break;
    case RO_NET_STATE_BLE_LOCAL_ONLY:
    default:
        hal_board_set_led_pattern(HAL_LED_PATTERN_OFF);
        break;
    }

    PR_NOTICE("[RO_USER | NET] Trang thai mang -> %s", tuya_net_mgr_state_str(new_state));
    if (s_state_cb != NULL) {
        s_state_cb(new_state);
    }
}

/* Lưu/đọc cờ chọn AP-Only vào Flash KV vì tuya_iot_reset() sẽ reboot chip trước khi vào Pairing */
static void tuya_net_save_ap_flag(bool ap_only)
{
    uint8_t val = ap_only ? 1U : 0U;
    OPERATE_RET rt = tal_kv_set(KV_KEY_AP_ONLY_BOOT, &val, 1U);
    if (rt != OPRT_OK) {
        PR_WARN("[RO_USER | NET] Luu co %s vao NVS that bai (err=%d)", KV_KEY_AP_ONLY_BOOT, rt);
    }
}

static bool tuya_net_load_ap_flag(void)
{
    uint8_t *buf = NULL;
    size_t   len = 0U;
    OPERATE_RET rt = tal_kv_get(KV_KEY_AP_ONLY_BOOT, &buf, &len);
    if ((rt != OPRT_OK) || (buf == NULL)) {
        return false;
    }
    bool ap_only = ((len >= 1U) && (buf[0] != 0U));
    /* Bắt buộc giải phóng vùng nhớ do tal_kv_get cấp phát động để không rò rỉ Heap */
    tal_kv_free(buf);
    return ap_only;
}

static void tuya_net_log_upgrade_info(const cJSON *upgrade)
{
    if (upgrade == NULL) {
        PR_WARN("[RO_USER | NET] Goi tin thong bao OTA bi rong (NULL)");
        return;
    }
    cJSON *ver_item = cJSON_GetObjectItemCaseSensitive((cJSON *)upgrade, "version");
    cJSON *sz_item  = cJSON_GetObjectItemCaseSensitive((cJSON *)upgrade, "size");
    PR_NOTICE("[RO_USER | NET] Co ban cap nhat OTA moi: phien_ban=%s, kich_thuoc=%d B",
              cJSON_IsString(ver_item) ? ver_item->valuestring : "?",
              cJSON_IsNumber(sz_item) ? sz_item->valueint : -1);
}

/* Giải mã nguồn phát lệnh DP để phân tách rõ luồng Cloud MQTT, LAN v3.5 và BLE Local trên log */
static inline const char *tuya_net_cmd_src_str(dp_cmd_type_t cmd_tp)
{
    switch (cmd_tp) {
    case DP_CMD_LAN:
        return "LAN_v3.5";
    case DP_CMD_MQ:
        return "MQTT_Cloud";
    case DP_CMD_TIMER:
        return "Timer";
    case DP_CMD_BT:
        return "BLE_Local";
    default:
        return "Khac";
    }
}

/* CẢNH BÁO ĐA LUỒNG (CORE 0):
 * Callback này chạy trực tiếp trên luồng mạng task_tuya_iot (Core 0).
 * Tuyệt đối KHÔNG chờ ACK UART, không gọi hàm blocking và không giữ Mutex qua I/O tại đây;
 * mọi tác vụ nghiệp vụ ở Phase 3+ phải đẩy qua FreeRTOS Queue sang Core 1. */
static void tuya_net_event_handler(tuya_iot_client_t *client, tuya_event_msg_t *event)
{
    (void)client;

    if (event == NULL) {
        return;
    }

    PR_DEBUG("[RO_USER | NET] Su kien SDK ID:%d (%s), HeapCon=%d B",
             event->id, EVENT_ID2STR(event->id), tal_system_get_free_heap_size());

    switch (event->id) {
    case TUYA_EVENT_BIND_START:
        /* Chưa có thông tin Wi-Fi -> bắt đầu mở quảng bá BLE/AP chờ người dùng ghép nối */
        s_cloud_up     = false;
        s_state_synced = false;
        tuya_net_set_state((s_pair_mode == RO_PAIR_MODE_AP_ONLY)
                           ? RO_NET_STATE_PAIRING_AP
                           : RO_NET_STATE_PAIRING_BLE);
        PR_NOTICE("[RO_USER | NET] San sang ghep noi Wi-Fi (%s, da khoa EZ Mode)",
                  (s_pair_mode == RO_PAIR_MODE_AP_ONLY) ? "AP Mode" : "BLE + AP");
        break;

    case TUYA_EVENT_ACTIVATE_SUCCESSED:
        /* Điểm ngoặt One-Shot: Sau khi kích hoạt AP thành công, xóa ngay cờ ro_pair_ap
         * để các lần reset thông thường về sau tự quay về mặc định BLE + AP. */
        if (s_pair_mode == RO_PAIR_MODE_AP_ONLY) {
            s_pair_mode = RO_PAIR_MODE_BLE_COMBO;
            tuya_net_save_ap_flag(false);
        }
        PR_NOTICE("[RO_USER | NET] Kich hoat Cloud thanh cong (devid=%s, LAN v3.5 bat)",
                  (s_client.activate.devid[0] != '\0') ? s_client.activate.devid : "?");
        break;

    case TUYA_EVENT_TIMESTAMP_SYNC:
        tuya_time_sync_on_cloud_sync();
        break;

    case TUYA_EVENT_MQTT_CONNECTED:
        s_cloud_up = true;
        tuya_net_set_state(RO_NET_STATE_CLOUD_ONLINE);
        break;

    case TUYA_EVENT_MQTT_DISCONNECT:
        s_cloud_up = false;
        /* KHÚC CUA BẢO TOÀN KẾT NỐI: Khi rớt mạng tuyệt đối KHÔNG xóa Wi-Fi NVS.
         * Nếu vẫn còn link Router thì chuyển sang WIFI_NO_CLOUD (LAN v3.5 vẫn điều khiển bình thường). */
        if (tuya_net_mgr_is_wifi_up()) {
            tuya_net_set_state(RO_NET_STATE_WIFI_NO_CLOUD);
        } else {
            tuya_net_set_state(RO_NET_STATE_BLE_LOCAL_ONLY);
        }
        break;

    case TUYA_EVENT_UPGRADE_NOTIFY:
        tuya_net_log_upgrade_info(event->value.asJSON);
        break;

    case TUYA_EVENT_RESET:
        s_cloud_up = false;
        PR_NOTICE("[RO_USER | NET] Nhan lenh Reset thiet bi (loai=%d)", event->value.asInteger);
        break;

    case TUYA_EVENT_RESET_COMPLETE:
        /* SDK đã xóa xong dữ liệu phiên bind trong KV -> reboot để khởi tạo lại sạch stack BLE/AP */
        PR_NOTICE("[RO_USER | NET] Da xoa xong phien Wi-Fi -> khoi dong lai vao che do ghep noi");
        tal_system_reset();
        break;

    case TUYA_EVENT_DP_RECEIVE_OBJ:
        /* Core 0 chỉ sao chép gói DP vào Queue non-blocking sang Core 1 (task_dp_engine),
         * gom chung 1 đường ống Confirm-State cho cả Cloud MQTT, LAN v3.5 và BLE Local. */
        if (event->value.dpobj != NULL) {
            PR_NOTICE("[RO_USER | DP_RX] App gui xuong %u lenh (kenh=%s[%d])",
                      (unsigned)event->value.dpobj->dpscnt,
                      tuya_net_cmd_src_str(event->value.dpobj->cmd_tp),
                      (int)event->value.dpobj->cmd_tp);
            tuya_dp_adapter_on_tuya_obj_rx(event->value.dpobj);
        }
        break;

    case TUYA_EVENT_DP_RECEIVE_RAW:
        if (event->value.dpraw != NULL) {
            PR_NOTICE("[RO_USER | DP_RX] App gui RAW DP %u (do_dai=%u B, kenh=%s[%d])",
                      (unsigned)event->value.dpraw->dp.id,
                      (unsigned)event->value.dpraw->dp.len,
                      tuya_net_cmd_src_str(event->value.dpraw->cmd_tp),
                      (int)event->value.dpraw->cmd_tp);
            tuya_dp_adapter_on_tuya_raw_rx(event->value.dpraw);
        }
        break;

    default:
        break;
    }
}

static bool tuya_net_network_check(void)
{
    netmgr_status_e status = NETMGR_LINK_DOWN;
    netmgr_conn_get(NETCONN_AUTO, NETCONN_CMD_STATUS, &status);
    return (status != NETMGR_LINK_DOWN);
}

/* Worker chạy trên WORKQ_SYSTEM để thực thi xóa Wi-Fi an toàn ngoài ngữ cảnh Timer/ISR/Core 1 */
static void tuya_net_reset_work_cb(void *data)
{
    ro_pair_mode_t mode = (ro_pair_mode_t)(uintptr_t)data;
    s_pair_mode = mode;
    tuya_net_save_ap_flag(mode == RO_PAIR_MODE_AP_ONLY);

#if defined(ENABLE_WIFI) && (ENABLE_WIFI == 1)
    uint32_t cfg_mask = (mode == RO_PAIR_MODE_AP_ONLY)
                        ? (uint32_t)NETCFG_TUYA_WIFI_AP
                        : (uint32_t)(NETCFG_TUYA_BLE | NETCFG_TUYA_WIFI_AP);
    (void)netmgr_conn_set(NETCONN_WIFI, NETCONN_CMD_NETCFG, &(netcfg_args_t){.type = cfg_mask});
#endif

    PR_NOTICE("[RO_USER | NET] Thuc thi Reset Wi-Fi sang che do %s",
              (mode == RO_PAIR_MODE_AP_ONLY) ? "AP_ONLY" : "BLE_COMBO");
    int rt = tuya_iot_reset(&s_client);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | NET] Loi tuya_iot_reset (err=%d)", rt);
    }
}

OPERATE_RET tuya_net_mgr_init(ro_net_state_cb_t state_cb)
{
    OPERATE_RET rt;

    if (s_inited) {
        return OPRT_OK;
    }

    s_state_cb = state_cb;

    tal_ota_register_cbs(&s_ota_cbs);

    /* Ưu tiên đọc License thật từ phân vùng Flash KV "tuya"; nếu chip trắng thì báo cảnh báo đỏ */
    if (tuya_authorize_read(&s_license) != OPRT_OK) {
        s_license.uuid    = TUYA_OPENSDK_UUID;
        s_license.authkey = TUYA_OPENSDK_AUTHKEY;
        PR_WARN("[RO_USER | NET] CHUA CO License trong Flash KV! Hay nap qua CLI: auth <UUID> <AUTHKEY>");
    }

    /* BẪY SDK QUAN TRỌNG (.firmware_key = NULL):
     * TuyaOpen kích hoạt Cloud bằng cặp PID + TuyaOpen Dedicated License (cờ isFK = false).
     * Nếu truyền chuỗi RO_FIRMWARE_KEY vào đây, SDK sẽ bật isFK = true và bị Cloud chặn kích hoạt
     * với lỗi "Non-matched firmware". */
    const tuya_iot_config_t cfg = {
        .software_ver  = RO_FW_VERSION,
        .productkey    = TUYA_PRODUCT_ID,
        .firmware_key  = NULL,
        .uuid          = s_license.uuid,
        .authkey       = s_license.authkey,
        .event_handler = tuya_net_event_handler,
        .network_check = tuya_net_network_check,
    };

    rt = tuya_iot_init(&s_client, &cfg);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | NET] Loi khoi tao tuya_iot_init (err=%d)", rt);
        return rt;
    }

#if defined(ENABLE_LIBLWIP) && (ENABLE_LIBLWIP == 1)
    TUYA_LwIP_Init();
#endif

    netmgr_type_e net_type = 0;
#if defined(ENABLE_WIFI) && (ENABLE_WIFI == 1)
    net_type |= NETCONN_WIFI;
#endif
    rt = netmgr_init(net_type);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | NET] Loi khoi tao netmgr_init (err=%d)", rt);
        return rt;
    }

    s_pair_mode = tuya_net_load_ap_flag() ? RO_PAIR_MODE_AP_ONLY : RO_PAIR_MODE_BLE_COMBO;

#if defined(ENABLE_WIFI) && (ENABLE_WIFI == 1)
    /* Khóa cứng tắt Wi-Fi EZ Mode (SmartConfig) do dễ lỗi trên Router Wi-Fi 6 / Mesh;
     * chỉ cho phép BLE + AP (hoặc riêng AP khi người dùng yêu cầu). */
    uint32_t netcfg_mask = (s_pair_mode == RO_PAIR_MODE_AP_ONLY)
                           ? (uint32_t)NETCFG_TUYA_WIFI_AP
                           : (uint32_t)(NETCFG_TUYA_BLE | NETCFG_TUYA_WIFI_AP);
    rt = netmgr_conn_set(NETCONN_WIFI, NETCONN_CMD_NETCFG, &(netcfg_args_t){.type = netcfg_mask});
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | NET] Loi cau hinh NETCFG BLE/AP (err=%d)", rt);
        return rt;
    }
#endif

    s_inited = true;
    /* Xác nhận phiên bản LAN đang biên dịch khớp cứng LPV3.5 (AES-128-GCM, TCP 6668) */
    if (strcmp(TUYA_LPV35, "3.5") != 0) {
        PR_ERR("[RO_USER | NET] Sai phien ban giao thuc LAN (%s != 3.5)!", TUYA_LPV35);
        return OPRT_COM_ERROR;
    }
    PR_INFO("[RO_USER | NET] Khoi tao mang OK (PID=%s, fw_key=NULL[TuyaOpen], ghep_noi=%s, LAN=v%s[AES-GCM], BLE_DP=%s)",
            TUYA_PRODUCT_ID,
            (s_pair_mode == RO_PAIR_MODE_AP_ONLY) ? "AP_ONLY" : "BLE_COMBO",
            TUYA_LPV35,
#if defined(ENABLE_BT_CTRL) && (ENABLE_BT_CTRL == 1)
            "BAT"
#else
            "TAT"
#endif
    );
    return OPRT_OK;
}

OPERATE_RET tuya_net_mgr_start(void)
{
    if (!s_inited) {
        return OPRT_COM_ERROR;
    }
    int rt = tuya_iot_start(&s_client);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | NET] Loi tuya_iot_start (err=%d)", rt);
        return rt;
    }
    return OPRT_OK;
}

void tuya_net_mgr_yield(void)
{
    tuya_iot_yield(&s_client);
}

/* Đẩy yêu cầu Reset Wi-Fi sang hàng đợi hệ thống để không gọi hàm nặng trực tiếp từ Timer/Core 1 */
OPERATE_RET tuya_net_mgr_request_reset(ro_pair_mode_t mode)
{
    if (!s_inited) {
        return OPRT_COM_ERROR;
    }
    return tal_workq_schedule(WORKQ_SYSTEM, tuya_net_reset_work_cb, (void *)(uintptr_t)mode);
}

/* Đối chiếu định kỳ trạng thái link Wi-Fi thực tế để cập nhật kịp thời LED khi tắt/bật nguồn Router */
void tuya_net_mgr_poll_link_status(void)
{
    if (!s_inited) {
        return;
    }
    /* Đang ở chế độ chờ ghép nối BLE/AP thì giữ nguyên nhịp chớp Pairing, không ghi đè */
    if ((s_net_state == RO_NET_STATE_PAIRING_BLE) || (s_net_state == RO_NET_STATE_PAIRING_AP)) {
        return;
    }
    if (s_cloud_up) {
        if (s_net_state != RO_NET_STATE_CLOUD_ONLINE) {
            tuya_net_set_state(RO_NET_STATE_CLOUD_ONLINE);
        }
        return;
    }

    /* Khi mất Cloud: phân tách rõ giữa rớt Internet WAN (còn Wi-Fi) và sập hẳn Router Wi-Fi */
    if (tuya_net_mgr_is_wifi_up()) {
        tuya_net_set_state(RO_NET_STATE_WIFI_NO_CLOUD);
    } else {
        tuya_net_set_state(RO_NET_STATE_BLE_LOCAL_ONLY);
    }
}

ro_net_state_t tuya_net_mgr_get_state(void)
{
    return s_net_state;
}

const char *tuya_net_mgr_state_str(ro_net_state_t state)
{
    switch (state) {
    case RO_NET_STATE_PAIRING_BLE:
        return "PAIRING_BLE";
    case RO_NET_STATE_PAIRING_AP:
        return "PAIRING_AP";
    case RO_NET_STATE_WIFI_NO_CLOUD:
        return "WIFI_NO_CLOUD";
    case RO_NET_STATE_CLOUD_ONLINE:
        return "CLOUD_ONLINE";
    case RO_NET_STATE_BLE_LOCAL_ONLY:
        return "BLE_LOCAL_ONLY";
    default:
        return "UNKNOWN";
    }
}

bool tuya_net_mgr_is_wifi_up(void)
{
    return tuya_net_network_check();
}

bool tuya_net_mgr_is_cloud_online(void)
{
    return s_cloud_up;
}

bool tuya_net_mgr_is_lan_connected(void)
{
    return tuya_lan_is_connected();
}

uint32_t tuya_net_mgr_get_lan_client_count(void)
{
    int cnt = tuya_lan_get_connect_client_num();
    return (cnt > 0) ? (uint32_t)cnt : 0U;
}

bool tuya_net_mgr_is_ble_connected(void)
{
#if defined(ENABLE_BT_CTRL) && (ENABLE_BT_CTRL == 1)
    return tuya_ble_is_connected();
#else
    return false;
#endif
}

tuya_iot_client_t *tuya_net_mgr_get_client(void)
{
    return &s_client;
}
