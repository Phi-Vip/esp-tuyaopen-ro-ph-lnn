/**
 * @file hal_board.c
 * @brief Triển khai HAL điều khiển LED mạng GPIO2 và đọc nút nhấn giữ 5s Reset Wi-Fi GPIO0.
 */

#include "hal/hal_board.h"
#include "app_config.h"

#include "driver/gpio.h"
#include "esp_err.h"
#include "tal_api.h"

/* Chu kỳ timer mềm 50 ms: vừa đủ làm bước lấy mẫu chống dội phím, vừa chia chẵn các nhịp chớp LED */
#define BOARD_POLL_TICK_MS      50U

static hal_board_reset_cb_t s_reset_cb      = NULL;
static hal_led_pattern_t    s_led_pattern   = HAL_LED_PATTERN_OFF;
static TIMER_ID             s_board_timer   = NULL;

static uint32_t s_led_elapsed_ms   = 0U;
static uint8_t  s_led_level        = 0U;
static uint32_t s_btn_low_ms       = 0U;
static uint8_t  s_btn_triggered    = 0U;
static uint8_t  s_board_inited     = 0U;

/* Chỉ ghi thanh ghi GPIO khi mức logic thực sự thay đổi để giảm gọi driver mỗi 50 ms */
static void hal_board_apply_led(uint8_t level)
{
    uint8_t normalized = (level != 0U) ? 1U : 0U;
    if (s_led_level != normalized) {
        s_led_level = normalized;
        (void)gpio_set_level((gpio_num_t)RO_LED_NET_GPIO, (uint32_t)normalized);
    }
}

/* Máy trạng thái cập nhật nhịp LED phi đồng bộ (chạy mỗi 50 ms trong timer mềm) */
static void hal_board_update_led(void)
{
    switch (s_led_pattern) {
    case HAL_LED_PATTERN_OFF:
        hal_board_apply_led(0U);
        break;

    case HAL_LED_PATTERN_CLOUD_ONLINE:
        hal_board_apply_led(1U);
        break;

    case HAL_LED_PATTERN_BLE_PAIR:
        /* Đảo trạng thái mỗi 125 ms -> chu kỳ chớp nhanh 250 ms */
        if (s_led_elapsed_ms >= RO_LED_BLINK_BLE_HALF_MS) {
            s_led_elapsed_ms = 0U;
            hal_board_apply_led((s_led_level == 0U) ? 1U : 0U);
        } else {
            s_led_elapsed_ms += BOARD_POLL_TICK_MS;
        }
        break;

    case HAL_LED_PATTERN_AP_PAIR:
        /* Đảo trạng thái mỗi 750 ms -> chu kỳ chớp chậm 1500 ms */
        if (s_led_elapsed_ms >= RO_LED_BLINK_AP_HALF_MS) {
            s_led_elapsed_ms = 0U;
            hal_board_apply_led((s_led_level == 0U) ? 1U : 0U);
        } else {
            s_led_elapsed_ms += BOARD_POLL_TICK_MS;
        }
        break;

    case HAL_LED_PATTERN_WIFI_NO_CLOUD: {
        /* Điểm ngoặt hiển thị lỗi Cloud: chớp bất đối xứng (sáng 150 ms / tắt 1850 ms)
         * để kỹ thuật viên nhìn mắt thường phân biệt ngay với chế độ chờ Pairing */
        uint32_t cycle_ms = RO_LED_BLINK_ERR_ON_MS + RO_LED_BLINK_ERR_OFF_MS;
        s_led_elapsed_ms  = (s_led_elapsed_ms + BOARD_POLL_TICK_MS) % cycle_ms;
        hal_board_apply_led((s_led_elapsed_ms < RO_LED_BLINK_ERR_ON_MS) ? 1U : 0U);
        break;
    }

    default:
        hal_board_apply_led(0U);
        break;
    }
}

/* Quét nút nhấn GPIO0 (Active-Low) với cơ chế lọc dội tự nhiên 50 ms và khóa bắn 1 lần (one-shot) */
static void hal_board_poll_button(void)
{
    int level = gpio_get_level((gpio_num_t)RO_BTN_RESET_GPIO);
    if (level == 0) {
        if (s_btn_low_ms < RO_BTN_RESET_HOLD_MS) {
            s_btn_low_ms += BOARD_POLL_TICK_MS;
        }
        /* Điểm ngoặt chốt lệnh Reset: Đủ 5000 ms giữ liên tục và s_btn_triggered == 0
         * giúp chỉ kích hoạt đúng 1 lần, không bị lặp lệnh nếu người dùng vẫn chưa nhả tay */
        if ((s_btn_low_ms >= RO_BTN_RESET_HOLD_MS) && (s_btn_triggered == 0U)) {
            s_btn_triggered = 1U;
            PR_NOTICE("[RO_USER | HAL_IO] Giu nut GPIO%d >= %u ms -> kich hoat Reset Wi-Fi",
                      RO_BTN_RESET_GPIO, (unsigned)RO_BTN_RESET_HOLD_MS);
            if (s_reset_cb != NULL) {
                s_reset_cb();
            }
        }
    } else {
        /* Nhả nút hoặc nhiễu ngắn < 5s -> xóa bộ đếm về 0 */
        s_btn_low_ms    = 0U;
        s_btn_triggered = 0U;
    }
}

static void hal_board_timer_cb(TIMER_ID timer_id, void *arg)
{
    (void)timer_id;
    (void)arg;

    hal_board_update_led();
    hal_board_poll_button();
}

OPERATE_RET hal_board_init(hal_board_reset_cb_t reset_cb)
{
    esp_err_t err;
    OPERATE_RET rt;

    /* Chống khởi tạo trùng làm tạo thừa timer mềm */
    if (s_board_inited != 0U) {
        s_reset_cb = reset_cb;
        return OPRT_OK;
    }

    /* CẢNH BÁO PHẦN CỨNG (GPIO2 Strapping Pin):
     * Tắt cả pull-up và pull-down nội để không làm lệch áp chân strapping của ESP32. */
    gpio_config_t led_cfg = {
        .pin_bit_mask = (1ULL << RO_LED_NET_GPIO),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&led_cfg);
    if (err != ESP_OK) {
        PR_ERR("[RO_USER | HAL_IO] Loi cau hinh chan LED GPIO%d (err=%d)", RO_LED_NET_GPIO, (int)err);
        return OPRT_COM_ERROR;
    }
    (void)gpio_set_level((gpio_num_t)RO_LED_NET_GPIO, 0U);
    s_led_level = 0U;

    /* Nút GPIO0 đấu kéo xuống GND khi nhấn -> bắt buộc bật pull-up nội */
    gpio_config_t btn_cfg = {
        .pin_bit_mask = (1ULL << RO_BTN_RESET_GPIO),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&btn_cfg);
    if (err != ESP_OK) {
        PR_ERR("[RO_USER | HAL_IO] Loi cau hinh nut nhan GPIO%d (err=%d)", RO_BTN_RESET_GPIO, (int)err);
        return OPRT_COM_ERROR;
    }

    s_reset_cb      = reset_cb;
    s_led_pattern   = HAL_LED_PATTERN_OFF;
    s_led_elapsed_ms = 0U;
    s_btn_low_ms    = 0U;
    s_btn_triggered = 0U;

    rt = tal_sw_timer_create(hal_board_timer_cb, NULL, &s_board_timer);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | HAL_IO] Tao timer quet LED/nut nhan that bai: %d", rt);
        return rt;
    }

    rt = tal_sw_timer_start(s_board_timer, BOARD_POLL_TICK_MS, TAL_TIMER_CYCLE);
    if (rt != OPRT_OK) {
        PR_ERR("[RO_USER | HAL_IO] Khoi chay timer quet LED/nut nhan that bai: %d", rt);
        return rt;
    }

    s_board_inited = 1U;
    PR_INFO("[RO_USER | HAL_IO] San sang (LED=GPIO%d, NutReset=GPIO%d)", RO_LED_NET_GPIO, RO_BTN_RESET_GPIO);
    return OPRT_OK;
}

void hal_board_set_led_pattern(hal_led_pattern_t pattern)
{
    if (s_led_pattern == pattern) {
        return;
    }
    s_led_pattern    = pattern;
    s_led_elapsed_ms = 0U;

    if (s_board_inited == 0U) {
        return;
    }

    /* Điểm ngoặt UX: Khi chuyển sang chế độ chớp, bật sáng LED ngay ở nhịp đầu tiên
     * để người dùng thấy phản hồi tức thì (tránh trễ tới 750 ms ở chế độ AP). */
    switch (pattern) {
    case HAL_LED_PATTERN_OFF:
        hal_board_apply_led(0U);
        break;
    case HAL_LED_PATTERN_CLOUD_ONLINE:
        hal_board_apply_led(1U);
        break;
    case HAL_LED_PATTERN_BLE_PAIR:
    case HAL_LED_PATTERN_AP_PAIR:
    case HAL_LED_PATTERN_WIFI_NO_CLOUD:
        hal_board_apply_led(1U);
        break;
    default:
        hal_board_apply_led(0U);
        break;
    }
}

hal_led_pattern_t hal_board_get_led_pattern(void)
{
    return s_led_pattern;
}
