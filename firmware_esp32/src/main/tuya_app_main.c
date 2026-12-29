/**
 * @file tuya_app_main.c
 * @brief Điểm khởi chạy chính (tuya_app_main) của firmware ESP32 máy lọc nước RO thông minh.
 *
 * Trách nhiệm cốt lõi (Phase 1):
 *  - Chẩn đoán lúc boot: Ghi nhận lý do reset, kiểm tra hộp đen Core Dump & trạng thái slot OTA.
 *  - Khởi tạo phần cứng qua lớp HAL (LED mạng GPIO2, nút Reset GPIO0 5s, UART2 GPIO21/22).
 *  - Phân tách cứng 2 nhân FreeRTOS: Core 0 chạy stack mạng TuyaOpen, Core 1 chạy giám sát & nghiệp vụ.
 *  - Cho ăn Watchdog (TWDT 10s) và chốt hợp lệ bản cập nhật OTA sau 60s chạy ổn định (Auto-Rollback).
 */

#include "app_config.h"
#include "dp_engine/dp_filter.h"
#include "dp_schema.h"
#include "hal/hal_board.h"
#include "hal/hal_uart.h"
#include "tuya_bridge/tuya_dp_adapter.h"
#include "tuya_bridge/tuya_net_mgr.h"
#include "tuya_bridge/tuya_time_sync.h"
#include "uart_proto/uart_parser.h"
#include "uart_proto/uart_tx_mgr.h"

#include <string.h>
#include "sdkconfig.h"
#include "cJSON.h"
#include "esp_core_dump.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "tal_api.h"
#include "tal_cli.h"
#include "tkl_output.h"
#include "tuya_authorize.h"

static TaskHandle_t s_tuya_iot_task_hdl = NULL;
static TaskHandle_t s_sys_mon_task_hdl  = NULL;
static bool         s_coredump_present  = false;
static bool         s_ota_confirmed     = false;

/* Kiểm tra dấu vết Crash ở lần chạy trước và trạng thái chờ thử tải của phân vùng OTA */
static void ro_boot_check_partitions_and_coredump(void)
{
    esp_reset_reason_t rst = esp_reset_reason();
    PR_NOTICE("[RO_USER | BOOT] Ly do Reset=%d | So DP chuan=%u", (int)rst, (unsigned)RO_DP_TOTAL_COUNT);

#if defined(CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH) && (CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH == 1)
    /* Vùng cảnh báo lỗi sau Crash: Phát hiện ảnh Core Dump trong Flash nhưng KHÔNG tự xóa,
     * giữ nguyên hiện trường để kỹ sư trích xuất backtrace trước khi xóa thủ công bằng CLI. */
    esp_err_t cd_err = esp_core_dump_image_check();
    if (cd_err == ESP_OK) {
        s_coredump_present = true;
        PR_ERR("[RO_USER | BOOT] PHAT HIEN CORE DUMP (tung bi Crash)! Hay kiem tra truoc khi xoa.");
    } else if (cd_err == ESP_ERR_NOT_FOUND) {
        PR_INFO("[RO_USER | BOOT] Kiem tra Core Dump: sach (chua co crash)");
    } else {
        PR_WARN("[RO_USER | BOOT] Kiem tra Core Dump tra ma 0x%x", (unsigned)cd_err);
    }
#else
    PR_WARN("[RO_USER | BOOT] Core dump Flash dang tat trong sdkconfig");
#endif

    /* Điểm ngoặt OTA Rollback: Nếu slot hiện tại vừa được nạp OTA mới (ESP_OTA_IMG_PENDING_VERIFY),
     * giữ s_ota_confirmed = false để buộc hệ thống phải sống ổn định đủ 60s mới khóa slot. */
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t   ota_st  = ESP_OTA_IMG_UNDEFINED;
    if (running != NULL) {
        if (esp_ota_get_state_partition(running, &ota_st) == ESP_OK) {
            PR_INFO("[RO_USER | BOOT] Dang chay phan vung=%s @ 0x%06lx (ota_state=%d)",
                    running->label, (unsigned long)running->address, (int)ota_st);
        }
        if (ota_st != ESP_OTA_IMG_PENDING_VERIFY) {
            s_ota_confirmed = true;
        }
    }
}

static void ro_on_board_reset_btn(void)
{
    (void)tuya_net_mgr_request_reset(RO_PAIR_MODE_BLE_COMBO);
}

/* Cầu nối sự kiện chuyển trạng thái mạng (chạy trên Core 0, mọi tác vụ đều non-blocking Queue) */
static void ro_on_net_state_changed(ro_net_state_t new_state)
{
    uart_tx_on_net_state_change(new_state);
    tuya_dp_adapter_on_net_state_change(new_state);
}

/* Cầu nối khi task_uart_rx bắt xong 1 khung nhóm hợp lệ -> khớp ACK TX và đánh thức task_dp_engine */
static void ro_on_uart_rx_group_frame(const mcu_group_frame_t *frame)
{
    uart_tx_on_rx_group_frame(frame);
    tuya_dp_adapter_wake();
}

/* Lệnh CLI chẩn đoán nhanh trạng thái mạng, RAM, UART2, CoreDump và giờ UTC+7 qua cổng UART0 */
static void ro_cli_status_cmd(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    POSIX_TM_S tm_now = {0};
    bool       has_tm = (tuya_time_sync_get_local(&tm_now) == OPRT_OK);
    size_t     uart_rx_buf = 0U;
    uart_parser_stats_t     rx_st   = {0};
    uart_tx_stats_t         tx_st   = {0};
    tuya_dp_adapter_stats_t dp_st   = {0};
    dp_filter_stats_t       filt_st = {0};
    (void)hal_uart_get_rx_buffered_len(&uart_rx_buf);
    (void)uart_parser_get_stats(&rx_st);
    (void)uart_tx_get_stats(&tx_st);
    (void)tuya_dp_adapter_get_stats(&dp_st);
    dp_filter_get_stats(&filt_st);

    PR_NOTICE("[RO_USER | CLI] === Trang thai he thong RO ESP32 (Phase 4) ===");
    PR_NOTICE("[RO_USER | CLI] Mang         : %s (wifi=%d, cloud=%d, lan_v35=%u, ble_dp=%d)",
              tuya_net_mgr_state_str(tuya_net_mgr_get_state()),
              tuya_net_mgr_is_wifi_up() ? 1 : 0,
              tuya_net_mgr_is_cloud_online() ? 1 : 0,
              (unsigned)tuya_net_mgr_get_lan_client_count(),
              tuya_net_mgr_is_ble_connected() ? 1 : 0);
    PR_NOTICE("[RO_USER | CLI] RAM Free/Min : %d / %u bytes",
              tal_system_get_free_heap_size(),
              (unsigned)esp_get_minimum_free_heap_size());
    PR_NOTICE("[RO_USER | CLI] UART2 RX Dem : %u bytes (TX=GPIO%d, RX=GPIO%d)",
              (unsigned)uart_rx_buf, RO_UART2_TX_PIN, RO_UART2_RX_PIN);
    PR_NOTICE("[RO_USER | CLI] UART RX Dem  : hop_le=%u, truot=%u, sai_chk=%u, roi_q=%u",
              (unsigned)rx_st.valid_frames, (unsigned)rx_st.resync_drop_bytes,
              (unsigned)rx_st.checksum_errors, (unsigned)rx_st.dp_queue_drops);
    PR_NOTICE("[RO_USER | CLI] UART TX Dem  : gui=%u, ack=%u, safety=%u, sync6=%u, thu_lai=%u, huy=%u",
              (unsigned)tx_st.frames_sent, (unsigned)tx_st.ctrl_acked,
              (unsigned)tx_st.safety_overrides, (unsigned)tx_st.query_all_completed,
              (unsigned)tx_st.retries_sent, (unsigned)tx_st.fail_fast_aborts);
    PR_NOTICE("[RO_USER | CLI] DP Thong ke  : mcu=%u, app_nhan=%u, tu_choi=%u, gui_cloud=%u, loi=%u, hoan_tac=%u",
              (unsigned)dp_st.mcu_frames_processed, (unsigned)dp_st.app_cmds_received,
              (unsigned)dp_st.app_cmds_rejected, (unsigned)dp_st.cloud_reports_sent,
              (unsigned)dp_st.cloud_report_errors, (unsigned)dp_st.fail_fast_rollbacks);
    PR_NOTICE("[RO_USER | CLI] Filter Loc   : uart_rx=%u, cloud_tx=%u, urgent=%u, flush30s=%u, giu_loc=%u, tiet_kiem=%u pct",
              (unsigned)filt_st.uart_rx_cnt, (unsigned)filt_st.cloud_tx_cnt,
              (unsigned)filt_st.urgent_bypass_cnt, (unsigned)filt_st.trailing_flush_cnt,
              (unsigned)filt_st.deadband_drop_cnt, (unsigned)filt_st.saved_pct);
    PR_NOTICE("[RO_USER | CLI] CoreDump     : %s | Chot OTA: %s",
              s_coredump_present ? "CO LOI" : "sach",
              s_ota_confirmed ? "roi" : "cho_60s");
    if (has_tm) {
        PR_NOTICE("[RO_USER | CLI] Gio VN (+07) : %04d-%02d-%02d %02d:%02d:%02d",
                  tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                  tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
    } else {
        PR_NOTICE("[RO_USER | CLI] Gio VN (+07) : chua dong bo");
    }
}

static void ro_cli_netcfg_cmd(int argc, char *argv[])
{
    if (argc < 2) {
        PR_NOTICE("[RO_USER | CLI] Cu phap: ro_netcfg <ble|ap>");
        return;
    }
    if (strcmp(argv[1], "ap") == 0) {
        (void)tuya_net_mgr_request_reset(RO_PAIR_MODE_AP_ONLY);
    } else if (strcmp(argv[1], "ble") == 0) {
        (void)tuya_net_mgr_request_reset(RO_PAIR_MODE_BLE_COMBO);
    } else {
        PR_ERR("[RO_USER | CLI] Che do '%s' khong hop le (chi dung ble hoac ap)", argv[1]);
    }
}

static void ro_cli_parts_cmd(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    PR_NOTICE("[RO_USER | CLI] === Bang phan vung Flash 8 MB ===");
    while (it != NULL) {
        const esp_partition_t *p = esp_partition_get(it);
        PR_NOTICE("[RO_USER | CLI]   %-12s type=0x%02x sub=0x%02x off=0x%06lx size=0x%06lx (%u KB)",
                  p->label, p->type, p->subtype,
                  (unsigned long)p->address, (unsigned long)p->size,
                  (unsigned)(p->size / 1024U));
        it = esp_partition_next(it);
    }
    esp_partition_iterator_release(it);
}

/* Lệnh CLI đổi nhanh độ chi tiết log lúc đang chạy mà không cần build/nạp lại */
static void ro_cli_log_cmd(int argc, char *argv[])
{
    if (argc < 2) {
        PR_NOTICE("[RO_USER | CLI] Cu phap: ro_log <info|debug|notice>");
        return;
    }
    if (strcmp(argv[1], "debug") == 0) {
        (void)tal_log_set_level(TAL_LOG_LEVEL_DEBUG);
        PR_NOTICE("[RO_USER | CLI] Da bat muc log DEBUG (hien thi ca log SDK xanh la)");
    } else if (strcmp(argv[1], "info") == 0) {
        (void)tal_log_set_level(TAL_LOG_LEVEL_INFO);
        PR_NOTICE("[RO_USER | CLI] Da dat muc log INFO (an log SDK xanh la, chi hien log chinh)");
    } else if (strcmp(argv[1], "notice") == 0) {
        (void)tal_log_set_level(TAL_LOG_LEVEL_NOTICE);
        PR_NOTICE("[RO_USER | CLI] Da dat muc log NOTICE (chi hien moc su kien quan trong & loi)");
    } else {
        PR_ERR("[RO_USER | CLI] Muc '%s' khong hop le (chon info | debug | notice)", argv[1]);
    }
}

/* CẢNH BÁO LỆNH TEST CRASH (TC-1.5):
 * Cố ý ghi vào con trỏ NULL để ép CPU sinh ngoại lệ Panic và kiểm chứng hộp đen Core Dump;
 * bắt buộc truyền đúng tham số "confirm" để chống gõ nhầm. */
static void ro_cli_crash_test_cmd(int argc, char *argv[])
{
    if ((argc >= 2) && (strcmp(argv[1], "confirm") == 0)) {
        PR_ERR("[RO_USER | CLI] Kich hoat Crash gia lap (NULL ptr) de test Core Dump TC-1.5!");
        volatile uint32_t *bad_ptr = (volatile uint32_t *)0x00000000UL;
        *bad_ptr = 0xDEADBEEFUL;
        return;
    }
    if ((argc >= 2) && (strcmp(argv[1], "erase") == 0)) {
#if defined(CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH) && (CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH == 1)
        esp_err_t err = esp_core_dump_image_erase();
        s_coredump_present = (err != ESP_OK);
        PR_NOTICE("[RO_USER | CLI] Da xoa Core Dump -> err=0x%x", (unsigned)err);
#else
        PR_WARN("[RO_USER | CLI] Core dump Flash dang tat trong sdkconfig");
#endif
        return;
    }
    PR_NOTICE("[RO_USER | CLI] Cu phap: ro_crash confirm (test crash) | ro_crash erase (xoa dump)");
}

static const cli_cmd_t s_ro_cli_cmds[] = {
    {.name = "ro_status", .help = "Xem trang thai mang, Heap, UART & DP", .func = ro_cli_status_cmd},
    {.name = "ro_log",    .help = "Doi muc log nong: ro_log <info|debug|notice>", .func = ro_cli_log_cmd},
    {.name = "ro_netcfg", .help = "Reset Wi-Fi: ro_netcfg <ble|ap>", .func = ro_cli_netcfg_cmd},
    {.name = "ro_parts",  .help = "In bang phan vung Flash 8 MB", .func = ro_cli_parts_cmd},
    {.name = "ro_crash",  .help = "Test Core Dump TC-1.5: ro_crash <confirm|erase>", .func = ro_cli_crash_test_cmd},
};

/* Task giám sát hệ thống ghim trên Core 1 (chu kỳ 1 giây) */
static void task_sys_monitor(void *arg)
{
    (void)arg;

    /* Đăng ký task vào Task Watchdog (10s): nếu Core 1 bị kẹt cứng, TWDT sẽ ép Panic + chụp Core Dump */
    if (esp_task_wdt_add(NULL) != ESP_OK) {
        PR_WARN("[RO_USER | SYS_MON] Khong dang ky duoc task_sys_mon vao TWDT");
    }

    uint32_t elapsed_sec = 0U;
    PR_NOTICE("[RO_USER | SYS_MON] Khoi chay task_sys_mon tren Core %d (prio=%u)",
              (int)xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(RO_SYS_MON_PERIOD_MS));
        (void)esp_task_wdt_reset();
        elapsed_sec++;

        tuya_net_mgr_poll_link_status();

        /* KHÚC CUA CHỐT AN TOÀN OTA (60 GIÂY):
         * Chỉ khi firmware mới chạy qua mốc 60s không Crash mới đánh dấu slot hợp lệ.
         * Nếu sập nguồn/Panic trước mốc này, Bootloader tự động rollback về bản cũ (Zero-Brick). */
        if (!s_ota_confirmed && ((elapsed_sec * RO_SYS_MON_PERIOD_MS) >= RO_OTA_ROLLBACK_CONFIRM_MS)) {
            esp_err_t ota_err = esp_ota_mark_app_valid_cancel_rollback();
            s_ota_confirmed = true;
            PR_NOTICE("[RO_USER | SYS_MON] Da chay on dinh qua 60s -> chot phan vung OTA hop le (err=0x%x)",
                      (unsigned)ota_err);
        }

        /* Định kỳ mỗi 30s in báo cáo sức khỏe bộ nhớ Heap & Stack High Watermark của 2 nhân */
        if ((elapsed_sec % RO_SYS_MON_LOG_INTERVAL_SEC) == 0U) {
            int      free_heap = tal_system_get_free_heap_size();
            uint32_t min_heap  = (uint32_t)esp_get_minimum_free_heap_size();
            UBaseType_t mon_wm = uxTaskGetStackHighWaterMark(NULL);
            UBaseType_t iot_wm = (s_tuya_iot_task_hdl != NULL)
                                 ? uxTaskGetStackHighWaterMark(s_tuya_iot_task_hdl)
                                 : 0U;
            TaskHandle_t rx_hdl = uart_parser_get_task_handle();
            TaskHandle_t tx_hdl = uart_tx_get_task_handle();
            TaskHandle_t dp_hdl = tuya_dp_adapter_get_task_handle();
            UBaseType_t rx_wm  = (rx_hdl != NULL) ? uxTaskGetStackHighWaterMark(rx_hdl) : 0U;
            UBaseType_t tx_wm  = (tx_hdl != NULL) ? uxTaskGetStackHighWaterMark(tx_hdl) : 0U;
            UBaseType_t dp_wm  = (dp_hdl != NULL) ? uxTaskGetStackHighWaterMark(dp_hdl) : 0U;
            dp_filter_stats_t filt_st = {0};
            dp_filter_get_stats(&filt_st);

            PR_INFO("[RO_USER | SYS_MON] Core=%d | Mang=%s | RAM=%d B (DayMin=%u B) | StackDu: mon=%u iot=%u rx=%u tx=%u dp=%u | Filter: rx=%u tx=%u tiet_kiem=%u pct",
                    (int)xPortGetCoreID(),
                    tuya_net_mgr_state_str(tuya_net_mgr_get_state()),
                    free_heap,
                    (unsigned)min_heap,
                    (unsigned)mon_wm,
                    (unsigned)iot_wm,
                    (unsigned)rx_wm,
                    (unsigned)tx_wm,
                    (unsigned)dp_wm,
                    (unsigned)filt_st.uart_rx_cnt,
                    (unsigned)filt_st.cloud_tx_cnt,
                    (unsigned)filt_st.saved_pct);

            /* Vùng cảnh báo đỏ SRAM: Báo động nếu Heap rớt dưới ngưỡng an toàn 60 KB */
            if ((uint32_t)free_heap < RO_MIN_FREE_HEAP_WARN_BYTES) {
                PR_WARN("[RO_USER | SYS_MON] CANH BAO RAM THAP: %d < %u bytes!",
                        free_heap, (unsigned)RO_MIN_FREE_HEAP_WARN_BYTES);
            }
        }
    }
}

/* Luồng khởi tạo tuần tự các dịch vụ nền tảng và đi vào vòng lặp mạng trên Core 0 */
static void ro_user_main(void)
{
    /* Bắt buộc nối bộ cấp phát của cJSON vào tal_malloc/tal_free ngay đầu tiên để thống nhất quản lý Heap */
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = tal_malloc, .free_fn = tal_free});

    (void)tal_time_service_init();
    (void)tal_log_init(RO_LOG_LEVEL_DEFAULT, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);

    PR_NOTICE("==========================================================");
    PR_NOTICE("  [RO_USER | BOOT] ESP32 May Loc Nuoc RO v%s (TuyaOpen)", RO_FW_VERSION);
    PR_NOTICE("  [RO_USER | BOOT] PID=%s | Commit=%s | Chip=%s", RO_PRODUCT_ID, OPEN_COMMIT, PLATFORM_CHIP);
    PR_NOTICE("  [RO_USER | BOOT] Log mac dinh=INFO (an SDK DEBUG). Go 'ro_log debug' neu can soi sau");
    PR_NOTICE("==========================================================");

    ro_boot_check_partitions_and_coredump();

    /* Điểm ngoặt thứ tự khởi tạo: Phải mount phân vùng KV ("tuya") thành công trước khi đọc License
     * và cấu hình mạng; nếu lỗi KV thì dừng fail-fast ngay vì không thể định danh thiết bị. */
    if (tal_kv_init(&(tal_kv_cfg_t){.seed = "vmlkasdh93dlvlcy", .key = "dflfuap134ddlduq"}) != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi tao Flash KV 'tuya' (tal_kv_init)!");
        return;
    }
    (void)tal_sw_timer_init();
    (void)tal_workq_init();

    (void)tal_cli_init();
    (void)tuya_authorize_init();
    (void)tal_cli_cmd_register(s_ro_cli_cmds, (uint8_t)(sizeof(s_ro_cli_cmds) / sizeof(s_ro_cli_cmds[0])));

    if (hal_board_init(ro_on_board_reset_btn) != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi tao hal_board_init!");
    }
    if (hal_uart_init() != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi tao hal_uart_init!");
    }

    (void)tuya_time_sync_init();
    if (tuya_dp_adapter_init() != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi tao tuya_dp_adapter_init!");
        return;
    }

    const uart_tx_cfg_t tx_cfg = {
        .on_ctrl_fail_rollback_cb = tuya_dp_adapter_on_ctrl_fail_rollback,
        .on_comm_lost_cb          = NULL, /* Phase 5 sẽ gắn cờ Bit 8 mcu_comm_lost */
        .raw_write_fn             = NULL,
    };
    if (uart_tx_init(&tx_cfg) != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi tao uart_tx_init!");
        return;
    }

    const uart_parser_cfg_t rx_cfg = {
        .dp_group_queue         = tuya_dp_adapter_get_mcu_rx_queue(),
        .on_tx_ack_frame_cb     = ro_on_uart_rx_group_frame,
        .send_wifi_reset_ack_cb = uart_tx_enqueue_wifi_reset_ack,
        .on_valid_rx_cb         = NULL, /* Phase 5 sẽ gắn xóa cờ Bit 8 mcu_comm_lost */
        .on_wifi_reset_req_cb   = NULL,
    };
    if (uart_parser_init(&rx_cfg) != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi tao uart_parser_init!");
        return;
    }

    if (tuya_net_mgr_init(ro_on_net_state_changed) != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi tao tuya_net_mgr_init!");
        return;
    }

    /* Khởi chạy các task nghiệp vụ trên Core 1 (Prio RX=12, TX=11, DP=9) trước khi mở mạng */
    if (uart_parser_start() != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi tao task uart_parser_start!");
    }
    if (uart_tx_start() != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi tao task uart_tx_start!");
    }
    if (tuya_dp_adapter_start() != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi tao task tuya_dp_adapter_start!");
    }

    if (tuya_net_mgr_start() != OPRT_OK) {
        PR_ERR("[RO_USER | BOOT] Loi khoi chay tuya_net_mgr_start!");
        return;
    }

    /* Tách nhánh thực thi: Đẩy task giám sát (và các task UART/DP ở Phase 3) sang Core 1 */
    BaseType_t xret = xTaskCreatePinnedToCore(task_sys_monitor,
                                              "task_sys_mon",
                                              RO_TASK_SYS_MON_STACK_BYTES,
                                              NULL,
                                              RO_TASK_SYS_MON_PRIO,
                                              &s_sys_mon_task_hdl,
                                              RO_CORE_APP);
    if (xret != pdPASS) {
        PR_ERR("[RO_USER | BOOT] Loi tao task_sys_monitor tren Core %d!", RO_CORE_APP);
    }

    PR_NOTICE("[RO_USER | BOOT] Vao vong lap mang tuya_iot_yield tren Core %d (prio=%u)",
              (int)xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    /* Vòng lặp chính duy trì kết nối MQTT/LAN/BLE của TuyaOpen nằm trọn trên Core 0 */
    for (;;) {
        tuya_net_mgr_yield();
    }
}

static void task_tuya_iot(void *arg)
{
    (void)arg;
    ro_user_main();
    vTaskDelete(NULL);
}

/* Điểm nhập do TuyaOpen SDK gọi sau khi khởi động RTOS:
 * Ghim cứng task_tuya_iot (stack 6 KB đủ gánh bắt tay mbedTLS) vào Core 0 (RO_CORE_NETWORK). */
void tuya_app_main(void)
{
    BaseType_t xret = xTaskCreatePinnedToCore(task_tuya_iot,
                                              "task_tuya_iot",
                                              RO_TASK_TUYA_IOT_STACK_BYTES,
                                              NULL,
                                              RO_TASK_TUYA_IOT_PRIO,
                                              &s_tuya_iot_task_hdl,
                                              RO_CORE_NETWORK);
    if (xret != pdPASS) {
        tkl_log_output("[FATAL] xTaskCreatePinnedToCore(task_tuya_iot) failed!\r\n");
    }
}
