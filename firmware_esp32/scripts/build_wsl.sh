#!/usr/bin/env bash
set -euo pipefail

# Script tự động hóa build firmware_esp32 bằng TuyaOpen (tos.py) trên WSL2/Ubuntu.
# Áp đặt sạch partitions_8mb.csv và sdkconfig.defaults vào cây build ESP-IDF
# mà TUYỆT ĐỐI KHÔNG chỉnh sửa mã nguồn vendor bên trong ~/TuyaOpen.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FW_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
TUYA_OPEN_ROOT="${TUYA_OPEN_ROOT:-$HOME/TuyaOpen}"
ESP32_PLAT_DIR="${TUYA_OPEN_ROOT}/platform/ESP32"
ESP32_SDK_DIR="${ESP32_PLAT_DIR}/tuya_open_sdk"

if [ ! -f "${TUYA_OPEN_ROOT}/export.sh" ]; then
    echo "Error: TuyaOpen not found at ${TUYA_OPEN_ROOT}" >&2
    exit 1
fi

set +u
cd "${TUYA_OPEN_ROOT}"
# shellcheck source=/dev/null
. ./export.sh
set -u

cd "${FW_DIR}"

# Tạo bản tạm sdkconfig.defaults kèm đường dẫn tuyệt đối tới partitions_8mb.csv theo máy đang chạy
TMP_SDKCFG="$(mktemp /tmp/ro_sdkconfig_XXXX.defaults)"
trap 'rm -f "${TMP_SDKCFG}"' EXIT
cp "${FW_DIR}/sdkconfig.defaults" "${TMP_SDKCFG}"
{
    echo ""
    echo "# Đường dẫn thực tế tới bảng phân vùng lúc build (tạo động, không lưu cứng vào Git)"
    echo "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"${FW_DIR}/partitions_8mb.csv\""
    echo "CONFIG_PARTITION_TABLE_FILENAME=\"${FW_DIR}/partitions_8mb.csv\""
} >> "${TMP_SDKCFG}"

# Điểm ngoặt 1: Nếu thư mục staging của TuyaOpen đang trỏ sang project/chip khác,
# chạy khởi tạo tos.py build một lượt để chốt đúng .app = ro_smart_tuya_esp32 và .target = esp32.
CUR_APP="$(cat "${ESP32_PLAT_DIR}/.app" 2>/dev/null || true)"
CUR_TARGET="$(cat "${ESP32_PLAT_DIR}/.target" 2>/dev/null || true)"

if [ "${CUR_APP}" != "ro_smart_tuya_esp32" ] || [ "${CUR_TARGET}" != "esp32" ]; then
    echo "[build_wsl] Initializing platform target for ro_smart_tuya_esp32 (esp32)..."
    rm -rf "${FW_DIR}/.build"
    tos.py build
fi

# Kiểm tra xem sdkconfig hiện hành đã đồng bộ với sdkconfig.defaults mới nhất chưa
NEEDS_RECONF=0
if [ ! -f "${ESP32_SDK_DIR}/sdkconfig" ] || [ "${FW_DIR}/sdkconfig.defaults" -nt "${ESP32_SDK_DIR}/sdkconfig" ]; then
    NEEDS_RECONF=1
elif ! grep -q "CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y" "${ESP32_SDK_DIR}/sdkconfig" \
  || ! grep -q "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y" "${ESP32_SDK_DIR}/sdkconfig" \
  || ! grep -q "CONFIG_MBEDTLS_DYNAMIC_FREE_CONFIG_DATA=y" "${ESP32_SDK_DIR}/sdkconfig" \
  || ! grep -q "CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM=16" "${ESP32_SDK_DIR}/sdkconfig" \
  || ! grep -q "CONFIG_LWIP_MAX_SOCKETS=10" "${ESP32_SDK_DIR}/sdkconfig" \
  || ! grep -q "CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN=4096" "${ESP32_SDK_DIR}/sdkconfig" \
  || ! grep -q "CONFIG_BTDM_CTRL_BLE_MAX_CONN=1" "${ESP32_SDK_DIR}/sdkconfig" \
  || ! grep -q "${FW_DIR}/partitions_8mb.csv" "${ESP32_SDK_DIR}/sdkconfig"; then
    NEEDS_RECONF=1
fi

if [ "${NEEDS_RECONF}" -eq 1 ]; then
    echo "[build_wsl] Applying firmware_esp32/sdkconfig.defaults & partitions_8mb.csv..."
    rm -f "${ESP32_SDK_DIR}/sdkconfig"
    (
        export IDF_PATH="${ESP32_PLAT_DIR}/esp-idf"
        export IDF_TOOLS_PATH="${ESP32_PLAT_DIR}/.espressif"
        set +u
        # shellcheck source=/dev/null
        . "${IDF_PATH}/export.sh" >/dev/null
        set -u
        cd "${ESP32_SDK_DIR}"
        idf.py -D "SDKCONFIG_DEFAULTS=sdkconfig_esp32;${TMP_SDKCFG}" reconfigure
    )
    # KHÚC CUA QUAN TRỌNG (Bẫy build_setup.py của TuyaOpen):
    # Xóa CMakeCache.txt & build.ninja để ép CMake nạp lại biến môi trường của tos.py ở bước sau,
    # NHƯNG PHẢI GIỮ LẠI build/config/sdkconfig.h để build_setup.py không xóa trắng sdkconfig vừa tạo.
    rm -f "${ESP32_SDK_DIR}/build/CMakeCache.txt" "${ESP32_SDK_DIR}/build/build.ninja"
    # Xóa file object cũ để tuya_app_main.c biên dịch lại theo các macro mới trong sdkconfig.h
    rm -f "${FW_DIR}/.build/CMakeFiles/tuyaapp.dir"*"/tuya_app_main.c.o" 2>/dev/null || true
    find "${FW_DIR}/.build/CMakeFiles/tuyaapp.dir" -name "tuya_app_main.c.o" -delete 2>/dev/null || true
fi

echo "[build_wsl] Building firmware_esp32..."
tos.py build

echo "[build_wsl] Copying output binaries to ${FW_DIR}/dist/..."
ls -lh "${FW_DIR}/dist/"*/*.bin 2>/dev/null || true
