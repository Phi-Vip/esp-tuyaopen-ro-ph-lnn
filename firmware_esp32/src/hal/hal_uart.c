/**
 * @file hal_uart.c
 * @brief Triển khai driver UART2 cho ESP32-WROOM-32E-N8 (TX=GPIO21, RX=GPIO22, 115200 8-N-1).
 */

#include "hal/hal_uart.h"
#include "app_config.h"

#include "driver/uart.h"
#include "esp_err.h"
#include "tal_api.h"

static QueueHandle_t s_uart2_evt_queue = NULL;
static uint8_t       s_uart2_inited    = 0U;

OPERATE_RET hal_uart_init(void)
{
    esp_err_t err;

    if (s_uart2_inited != 0U) {
        return OPRT_OK;
    }

    const uart_config_t cfg = {
        .baud_rate           = RO_UART2_BAUDRATE,
        .data_bits           = UART_DATA_8_BITS,
        .parity              = UART_PARITY_DISABLE,
        .stop_bits           = UART_STOP_BITS_1,
        .flow_ctrl           = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk          = UART_SCLK_DEFAULT,
    };

    /* Cài đặt driver trước kèm Event Queue từ ISR để task_uart_rx ngủ chờ sự kiện (không polling) */
    err = uart_driver_install((uart_port_t)RO_UART2_PORT_NUM,
                              RO_UART2_HW_RX_BUF_BYTES,
                              RO_UART2_HW_TX_BUF_BYTES,
                              RO_UART2_EVT_QUEUE_LEN,
                              &s_uart2_evt_queue,
                              0);
    if (err != ESP_OK) {
        PR_ERR("[RO_USER | HAL_UART] Loi cai dat driver UART%d (err=%d)", RO_UART2_PORT_NUM, (int)err);
        return OPRT_COM_ERROR;
    }

    /* Vùng dọn dẹp lỗi (Rollback): Nếu bước cấu hình tham số hoặc gán chân bên dưới lỗi,
     * bắt buộc gỡ uart_driver_delete() ngay để tránh rò rỉ bộ nhớ Heap và treo ngắt. */
    err = uart_param_config((uart_port_t)RO_UART2_PORT_NUM, &cfg);
    if (err != ESP_OK) {
        PR_ERR("[RO_USER | HAL_UART] Loi cau hinh tham so UART%d (err=%d)", RO_UART2_PORT_NUM, (int)err);
        (void)uart_driver_delete((uart_port_t)RO_UART2_PORT_NUM);
        s_uart2_evt_queue = NULL;
        return OPRT_COM_ERROR;
    }

    err = uart_set_pin((uart_port_t)RO_UART2_PORT_NUM,
                       RO_UART2_TX_PIN,
                       RO_UART2_RX_PIN,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        PR_ERR("[RO_USER | HAL_UART] Loi gan chan UART2 TX=%d RX=%d (err=%d)",
               RO_UART2_TX_PIN, RO_UART2_RX_PIN, (int)err);
        (void)uart_driver_delete((uart_port_t)RO_UART2_PORT_NUM);
        s_uart2_evt_queue = NULL;
        return OPRT_COM_ERROR;
    }

    /* Xóa sạch byte rác sinh ra do gai nhiễu điện áp trên chân RX trong lúc chuyển mux GPIO */
    (void)uart_flush_input((uart_port_t)RO_UART2_PORT_NUM);
    s_uart2_inited = 1U;

    PR_INFO("[RO_USER | HAL_UART] UART%d san sang (%d bps 8N1, TX=GPIO%d, RX=GPIO%d, dem=%u B)",
            RO_UART2_PORT_NUM,
            RO_UART2_BAUDRATE,
            RO_UART2_TX_PIN,
            RO_UART2_RX_PIN,
            (unsigned)RO_UART2_HW_RX_BUF_BYTES);
    return OPRT_OK;
}

OPERATE_RET hal_uart_deinit(void)
{
    if (s_uart2_inited == 0U) {
        return OPRT_OK;
    }

    esp_err_t err = uart_driver_delete((uart_port_t)RO_UART2_PORT_NUM);
    s_uart2_evt_queue = NULL;
    s_uart2_inited    = 0U;

    if (err != ESP_OK) {
        PR_ERR("[RO_USER | HAL_UART] Loi go driver UART%d (err=%d)", RO_UART2_PORT_NUM, (int)err);
        return OPRT_COM_ERROR;
    }
    return OPRT_OK;
}

/* Chốt chặn an toàn biên: Từ chối ngay nếu driver chưa init, con trỏ NULL hoặc độ dài = 0 */
int hal_uart_write(const uint8_t *data, size_t len)
{
    if ((s_uart2_inited == 0U) || (data == NULL) || (len == 0U)) {
        return -1;
    }
    return uart_write_bytes((uart_port_t)RO_UART2_PORT_NUM, data, len);
}

int hal_uart_read(uint8_t *buf, size_t max_len, uint32_t timeout_ms)
{
    if ((s_uart2_inited == 0U) || (buf == NULL) || (max_len == 0U)) {
        return -1;
    }
    /* timeout_ms = 0 trả thẳng 0 tick (non-blocking), tránh sai số làm tròn pdMS_TO_TICKS */
    TickType_t ticks = (timeout_ms == 0U) ? 0U : pdMS_TO_TICKS(timeout_ms);
    return uart_read_bytes((uart_port_t)RO_UART2_PORT_NUM, buf, (uint32_t)max_len, ticks);
}

QueueHandle_t hal_uart_get_event_queue(void)
{
    return s_uart2_evt_queue;
}

OPERATE_RET hal_uart_get_rx_buffered_len(size_t *out_len)
{
    if ((s_uart2_inited == 0U) || (out_len == NULL)) {
        return OPRT_INVALID_PARM;
    }

    size_t buffered = 0U;
    esp_err_t err   = uart_get_buffered_data_len((uart_port_t)RO_UART2_PORT_NUM, &buffered);
    if (err != ESP_OK) {
        return OPRT_COM_ERROR;
    }

    *out_len = buffered;
    return OPRT_OK;
}
