# ĐẶC TẢ KIẾN TRÚC THIẾT KẾ FIRMWARE ESP32 — HỆ THỐNG MÁY LỌC NƯỚC IOT (TUYA OEM)

> [!NOTE]
> **[Archived Baseline — v1.0]:** Tài liệu này là bản định hướng kiến trúc thương mại ban đầu (thời kỳ dự kiến dùng TuyaOS, giao thức `0x55 0xAA`, Heartbeat và Dual-MCU OTA). Kể từ **`v2.0`**, dự án đã chuẩn hóa sang **TuyaOpen (`tos.py` + ESP-IDF)** và **UART cố định 9 byte (`0xA0...0xAF`, không Heartbeat, không MCU OTA, 26 DP)**. Vui lòng tham chiếu các tài liệu hiệu lực mới nhất tại:
> - [KẾ HOẠCH TRIỂN KHAI FIRM ESP RO SMART IOT TUYA THEO TỪNG GIAI ĐOẠN.md](./KẾ%20HOẠCH%20TRIỂN%20KHAI%20FIRM%20ESP%20RO%20SMART%20IOT%20TUYA%20THEO%20TỪNG%20GIAI%20ĐOẠN.md) (`v2.0`)
> - [TÓM TẮT CHI TIẾT LUỒNG LOGIC HOẠT ĐỘNG ESP RO IOT TUYA.md](./TÓM%20TẮT%20CHI%20TIẾT%20LUỒNG%20LOGIC%20HOẠT%20ĐỘNG%20ESP%20RO%20IOT%20TUYA.md) (`v2.0`)
> - [ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md](./ĐẶC%20TẢ%20GIAO%20THỨC%20UART%20ESP32%20-%20MAIN%20MCU.md) (`v1.0`)

- **Phiên bản tài liệu:** `v1.0 — Architecture Baseline`
- **Kiến trúc phần cứng:** Dual-MCU (`Main MCU` điều khiển công suất & cảm biến $\leftrightarrow$ `ESP32` thuần Network Co-Processor qua UART)
- **Nền tảng Firmware ESP32:** `TuyaOS (Wi-Fi + BLE General MCU Docking Framework)`
- **Hạ tầng Cloud & Khu vực:** Tuya Cloud — Singapore Data Center (`Region AY`)
- **Mô hình App:** Ứng dụng thương hiệu riêng (OEM App) tích hợp Tuya Smart App SDK + Backend nhận sự kiện qua Apache Pulsar MQ
- **Đối tượng sử dụng:** Đội Firmware (ESP32 & Main MCU), Đội Mobile/Backend và AI Coding Agent

---

## 0. Quyết định Kiến trúc Nền tảng (Core Architectural Decision)

Hệ thống áp dụng mô hình **tách cứng 2 vi điều khiển (Dual-MCU Architecture)** nhằm cô lập hoàn toàn rủi ro mạng, treo Wi-Fi hoặc quá trình cập nhật OTA khỏi khối điện áp cao 220V và hệ thống gia nhiệt/làm lạnh.

### Lựa chọn Nền tảng Firmware cho ESP32
- **Giải pháp bắt buộc:** Chạy **TuyaOS (Wi-Fi + BLE General MCU Docking Framework)** trực tiếp trên dòng chip **ESP32** (khuyến nghị **ESP32-C3** để tối ưu chi phí BOM, hoặc **ESP32-WROOM-32E / ESP32-S3** khi cần dư tài nguyên RAM/Flash cho bộ đệm offline lớn).
- **Lý do kỹ thuật:** Đảm bảo tương thích **100%** với Tuya Smart App SDK (BLE Auto-Discovery, LAN Control v3.4/v3.5, đồng bộ Home/DP chuẩn, OTA Console) với trải nghiệm tương đương hoặc vượt trội các sản phẩm thương mại chính hãng trên thị trường (như Moes, Smart Life OEM).
- **Phương án bị loại bỏ:** Không sử dụng ESP-IDF + MQTT/TuyaLink thuần vì mất khả năng ghép nối BLE Auto-Discovery, mất điều khiển cục bộ LAN v3.4/v3.5 và không tương thích trực tiếp với luồng quản trị thiết bị B2C của Tuya Smart App SDK.

### Phân định Trách nhiệm Giữa Hai Vi Điều Khiển

| Thành phần | Trách nhiệm chính | Nguyên tắc bất biến |
| :--- | :--- | :--- |
| **Main MCU** *(STM32 / GD32 / Nuvoton)* | Đọc cảm biến (TDS, pH, NTC nóng/lạnh, lưu lượng, mức nước, rò rỉ), đóng cắt Relay/Triac gia nhiệt nóng/lạnh, bơm, van điện từ, điều khiển màn hình/phím cảm ứng, tính tuổi thọ lõi lọc và thực thi bảo vệ an toàn phần cứng. | **Có quyền phủ quyết (Safety Override):** Luôn kiểm tra điều kiện an toàn trước khi thực thi mọi lệnh nhận từ ESP32. |
| **ESP32** *(TuyaOS Network Co-Processor)* | Quản lý kết nối Wi-Fi/BLE, ghép nối Pairing, giao tiếp MQTT Cloud & TCP/UDP LAN, quản lý Device Shadow, lọc Deadband/Throttling, đồng bộ thời gian thực, lưu bộ đệm ngoại tuyến và điều phối Dual-MCU OTA. | **Không điều khiển trực tiếp tải công suất:** Chỉ chuyển tiếp lệnh đã chuẩn hóa và đồng bộ trạng thái xác nhận thực tế từ Main MCU. |

---

## 1. Chuẩn Kết nối & Ghép nối (Pairing & Provisioning)

Thiết kế luồng ghép nối tối ưu tỷ lệ thành công trên mọi dòng Router (kể cả Router băng tần kép gộp 2.4GHz/5GHz và Wi-Fi Mesh):

1. **Chế độ ưu tiên 1 — BLE 5.0 + Wi-Fi 2.4GHz Combo (Auto-Discovery):**
   - Ở trạng thái chờ ghép nối, ESP32 phát gói tin **BLE Advertising** theo định dạng chuẩn Tuya (chứa `Product ID - PID`, cờ trạng thái chưa kích hoạt và địa chỉ MAC mã hóa).
   - App thương hiệu (tích hợp Tuya Smart App SDK) tự động quét BLE, hiển thị pop-up phát hiện máy lọc nước ngay khi người dùng mở App.
   - App truyền `SSID`, `Wi-Fi Password` (2.4GHz) và `Pairing Token` sang ESP32 qua kênh BLE GATT đã mã hóa. Tỷ lệ ghép nối thành công thực tế đạt $> 98\%$.
2. **Chế độ dự phòng — Wi-Fi AP Mode (Hotspot):**
   - Kích hoạt tự động hoặc chuyển chế độ bằng nút bấm vật lý nếu điện thoại người dùng gặp lỗi Bluetooth.
   - ESP32 phát điểm truy cập `SmartLife-XXXX` (hoặc tên thương hiệu riêng `BrandName-XXXX` theo cấu hình OEM) và nhận thông tin cấu hình qua lệnh `0x10` (AP Pairing Config).
   - **Cấu hình bắt buộc:** Tắt bỏ **Wi-Fi EZ Mode (SmartConfig)** trên bản phát hành thương mại do tỷ lệ lỗi cao trên các router Wi-Fi 6 / Mesh hiện đại.
3. **Điều khiển Cục bộ Dự phòng qua BLE (BLE Local Fallback):**
   - Kích hoạt tính năng BLE Local Control của TuyaOS để người dùng vẫn có thể bật/tắt nóng lạnh và xem chỉ số TDS/pH ở khoảng cách gần khi router Wi-Fi nhà khách hàng bị hỏng hoặc mất điện.
4. **Quy chuẩn Đồng bộ Trạng thái Mạng & Đèn LED (qua UART):**
   - Người dùng nhấn giữ nút Wi-Fi trên mặt máy **5 giây** $\rightarrow$ Main MCU gửi lệnh Reset Wi-Fi (`0x04`) sang ESP32 $\rightarrow$ ESP32 xóa thông tin mạng cũ, chuyển chế độ Pairing và phản hồi mã trạng thái (`0x03`) để Main MCU điều khiển LED:
     - **Nháy nhanh (chu kỳ 250 ms):** Chế độ BLE + Wi-Fi Combo.
     - **Nháy chậm (chu kỳ 1500 ms):** Chế độ AP Mode.
     - **Sáng đứng ổn định:** Đã kết nối Wi-Fi và Tuya Cloud thành công.
     - **Tắt hoặc nháy báo lỗi:** Mất kết nối Wi-Fi / Cloud.

---

## 2. Chuẩn Bảo mật Chính hãng Tuya (Giai đoạn Runtime & Truyền thông)

Hệ thống tuân thủ mô hình bảo mật 5 lớp khép kín chuẩn thương mại Tuya và đồng bộ hoàn toàn với đặc tả App OEM:

| Tầng bảo mật | Cơ chế chuẩn Tuya | Yêu cầu triển khai chi tiết |
| :--- | :--- | :--- |
| **1. Định danh Thiết bị** | **One-Device-One-Secret** | Mỗi bo mạch ESP32 được nạp 1 cặp `UUID` và `AuthKey` (License Tuya) duy nhất vào phân vùng NVS riêng biệt; tuyệt đối không dùng chung khóa giữa các thiết bị. |
| **2. Kênh Pairing BLE** | Mã hóa phiên AES-128 + trao đổi khóa động | Mật khẩu Wi-Fi và Pairing Token truyền từ App sang ESP32 được mã hóa toàn phần trên kênh GATT, chống nghe lén gói tin BLE. |
| **3. Kênh LAN Nội bộ** | **Tuya Protocol v3.4 / v3.5 (`AES-128-GCM`)** | Sử dụng `LocalKey` 16 ký tự (cấp động bởi Cloud sau khi ghép nối), kèm Session Nonce, Authentication Tag 128-bit và `Sequence Number` tự tăng để chống Replay Attack. **Cấm hạ cấp xuống v3.3 (ECB).** |
| **4. Kênh Cloud MQTT** | **TLS 1.2 / 1.3 + `HMAC-SHA256`** | ESP32 xác thực chứng chỉ Root CA của Tuya; mật khẩu kết nối MQTT sinh động từ `DeviceSecret` + `Timestamp`, mã hóa payload AES-128. |
| **5. Định danh & Pháp lý VN** | **Decoupled Identity** | App và Backend chỉ đồng bộ mã băm ẩn danh một chiều (`brand_{SHA256(userId + salt)}`) sang Tuya Cloud Singapore. 100% thông tin định danh cá nhân (PII) lưu độc quyền trên máy chủ tại Việt Nam (tuân thủ Nghị định 13/2023/NĐ-CP và Nghị định 356/2025/NĐ-CP). |

---

## 3. Chuẩn Giao tiếp Đa tầng (Cloud, Local LAN & UART Nội bộ)

Toàn bộ thiết bị tại Việt Nam định tuyến cố định về cụm máy chủ **Singapore Data Center (`Region AY`)** để đạt độ trễ RTT tối ưu ($35\text{--}50\text{ ms}$).

### 3.1. Giao tiếp Mạng Ngoài (`ESP32` $\leftrightarrow$ `Cloud & LAN`)
- **Device $\leftrightarrow$ Cloud (`MQTT 3.1.1 over TLS` — Port `8883` / WSS `443`):**
  - Endpoint: `m1.tuyasg.com` / `m2.tuyasg.com`.
  - Keep-alive (`PINGREQ`/`PINGRESP`): chu kỳ **60–120 giây**.
  - Cơ chế tự kết nối lại sử dụng thuật toán **Exponential Backoff + Jitter** ($2\text{s} \rightarrow 4\text{s} \rightarrow 8\text{s} \dots$ tối đa $60\text{s}$) để chống bão kết nối (*Thundering Herd*) sau sự cố mất điện hoặc rớt mạng diện rộng.
- **Device $\leftrightarrow$ Local LAN (`UDP 6666/6667` + `TCP 6668`):**
  - ESP32 phát gói tin UDP Broadcast định kỳ trên port `6667` (mã hóa bằng khóa quy ước SDK) để App tự phát hiện IP nội bộ.
  - Mở TCP Server trên port `6668` xử lý các gói điều khiển cục bộ (`0x0D LAN Control`, `0x0E LAN Query`) với độ trễ $< 50\text{ ms}$, đảm bảo thiết bị vẫn điều khiển bình thường trong mạng nội bộ khi đứt kết nối Internet.

### 3.2. Giao tiếp Nội bộ UART (`ESP32` $\leftrightarrow$ `Main MCU`)
> **Phân định giao thức:** Khung nhị phân có `Sequence Number` 4-byte được dùng ở tầng **LAN TCP 6668**. Ở tầng dây nối vật lý **UART giữa ESP32 và Main MCU**, hệ thống sử dụng chuẩn **Tuya Standard MCU Serial Protocol** nhằm tương thích trực tiếp với thư viện Tuya MCU SDK nhẹ trên Main MCU.

- **Thông số vật lý:** `115200 bps`, `8-N-1` (8 data bits, No parity, 1 stop bit) — đảm bảo tốc độ truyền gói OTA cho Main MCU chỉ mất 15–30 giây.
- **Cấu trúc khung gói tin UART:**

```text
+---------------+---------+---------+------------------+--------------------+----------+
| Header (2B)   | Ver(1B) | Cmd(1B) | Data Length (2B) | Data Payload (N B) | Chk (1B) |
+---------------+---------+---------+------------------+--------------------+----------+
| 0x55   0xAA   |  0x00/  |  CmdID  |   Big-Endian     |   TLV / Raw Data   | Sum %256 |
|               |  0x03   |         |                  |                    |          |
+---------------+---------+---------+------------------+--------------------+----------+
```

- **Công thức Checksum:** $\text{Checksum} = \left(\sum \text{bytes từ Header đến hết Data Payload}\right) \bmod 256$.
- **Bảng mã lệnh UART cốt lõi giữa ESP32 và Main MCU:**

| Command ID | Chiều truyền | Tên lệnh | Mô tả chức năng & Cơ chế bắt tay |
| :--- | :--- | :--- | :--- |
| `0x00` / `0x01` | ESP32 $\leftrightarrow$ MCU | **Heartbeat** | ESP32 gửi mỗi 3–5 giây (lần đầu sau boot gửi `0x00`, các lần sau gửi `0x01`). Dùng để giám sát sống/chết 2 chiều. |
| `0x02` | ESP32 $\rightarrow$ MCU | **Query Product Info** | ESP32 đọc `PID`, phiên bản firmware Main MCU (`mcu_ver`) và chế độ vận hành khi khởi động. |
| `0x03` | ESP32 $\rightarrow$ MCU | **Report Network Status** | ESP32 báo trạng thái mạng (`0x00` BLE/Smart, `0x01` AP, `0x02` Wi-Fi OK/No Cloud, `0x04` Cloud Online) để MCU điều khiển LED. |
| `0x04` / `0x05` | MCU $\rightarrow$ ESP32 | **Reset Wi-Fi / Select Mode** | Kích hoạt từ thao tác nhấn giữ nút Wi-Fi vật lý trên mặt máy lọc nước. |
| `0x06` | ESP32 $\rightarrow$ MCU | **Send DP Command** | ESP32 truyền lệnh điều khiển từ App/Cloud xuống Main MCU dưới dạng TLV. |
| `0x07` | MCU $\rightarrow$ ESP32 | **Report DP Status** | Main MCU báo trạng thái thực tế sau khi thực thi lệnh hoặc khi cảm biến thay đổi (ESP32 trả ACK xác nhận). |
| `0x08` | ESP32 $\rightarrow$ MCU | **Query All DPs** | ESP32 yêu cầu Main MCU xả toàn bộ trạng thái DP hiện tại ngay sau khi vừa Online Cloud để đồng bộ tức thì lên App. |
| `0x0A` / `0x0B` | ESP32 $\leftrightarrow$ MCU | **MCU Firmware OTA** | ESP32 thông báo kích thước gói OTA (`0x0A`) và truyền từng block dữ liệu 256B/512B (`0x0B`) sang Main MCU. |
| `0x1C` | MCU $\rightarrow$ ESP32 | **Get Local Time** | Main MCU yêu cầu đồng bộ giờ địa phương (`YYYY-MM-DD HH:MM:SS`) từ ESP32 để tính tuổi thọ lõi lọc theo ngày và chạy lịch Eco cục bộ. |

---

## 4. Chuẩn Thiết kế DP Code (Data Point Schema)

Dữ liệu trạng thái và lệnh điều khiển giữa Main MCU và ESP32 được đóng gói theo chuẩn **TLV nhị phân**: `[DP_ID: 1B][DP_Type: 1B][DP_Len: 2B][DP_Value: NB]`, sau đó tầng TuyaOS trên ESP32 tự động tuần tự hóa sang JSON `{"dps": {"<id>": <val>}}` gửi lên App/Cloud.

### Quy tắc Thiết kế DP Bắt buộc
1. **Dùng số nguyên có `scale` thay cho số thực (Float):** Giao thức TLV chuẩn Tuya không hỗ trợ kiểu Float. Ví dụ: `ph_value` dùng `scale = 2` (giá trị `735` hiển thị trên App là `7.35`), nhiệt độ dùng `scale = 1` nếu cần độ phân giải $0.1^\circ\text{C}$.
2. **Gom toàn bộ cảnh báo lỗi vào một DP `fault` kiểu Bitmap (`0x05`):** Cho phép hiển thị đồng thời nhiều lỗi độc lập cùng lúc mà không ghi đè lẫn nhau.
3. **Phân quyền rõ ràng (`RW` vs `RO`):** Mọi thông số đo từ cảm biến và mã lỗi hệ thống bắt buộc đặt quyền `RO` (Chỉ báo cáo).

### Bảng Quy hoạch DP Code Chuẩn cho Máy Lọc Nước

| DP ID | DP Code | Kiểu TLV | Quyền | Dải giá trị & Mô tả kỹ thuật |
| :--- | :--- | :--- | :--- | :--- |
| `1` | `switch` | Boolean (`0x01`) | RW | Nguồn tổng / chế độ chờ (Standby) của máy lọc nước. |
| `2` | `switch_hot` | Boolean (`0x01`) | RW | Bật/tắt hệ thống gia nhiệt nước nóng. |
| `3` | `switch_cold` | Boolean (`0x01`) | RW | Bật/tắt hệ thống làm lạnh (Block / Chip bán dẫn). |
| `4` | `child_lock` | Boolean (`0x01`) | RW | Khóa an toàn trẻ em cho vòi nước nóng trên bảng điều khiển. |
| `5` | `wash` | Boolean (`0x01`) | RW | Kích hoạt chu trình tự động sục rửa màng RO (Auto-Flush). |
| `6` | `temp_hot_set` | Value (`0x02`) | RW | Nhiệt độ nước nóng cài đặt (`45–95`, `step = 1`, đơn vị $^\circ\text{C}$). |
| `7` | `temp_hot_cur` | Value (`0x02`) | RO | Nhiệt độ thực tế bầu nước nóng (`0–100`, đơn vị $^\circ\text{C}$). |
| `8` | `temp_cold_cur` | Value (`0x02`) | RO | Nhiệt độ thực tế bầu nước lạnh (`0–50`, đơn vị $^\circ\text{C}$). |
| `9` | `tds_in` | Value (`0x02`) | RO | Chỉ số TDS nước cấp đầu vào (`0–2000 ppm`). |
| `10` | `tds_out` | Value (`0x02`) | RO | Chỉ số TDS nước tinh khiết sau lọc (`0–1000 ppm`). |
| `11` | `ph_value` | Value (`0x02`) | RO | Độ pH nước sau lọc (`0–1400`, `scale = 2` $\rightarrow$ `0.00–14.00`). |
| `12` | `flow_rate` | Value (`0x02`) | RO | Lưu lượng dòng chảy tức thời khi đang lọc/rót (`mL/phút`). |
| `13` | `water_total` | Value (`0x02`) | RO | Tổng lượng nước lọc tích lũy (`Lít`). |
| `14` | `work_status` | Enum (`0x04`) | RO | `standby`, `filtering`, `flushing`, `heating`, `cooling`, `water_full`, `water_shortage`, `fault`. |
| `15–24` | `filter_life_1`..`N` | Value (`0x02`) | RO | Phần trăm tuổi thọ còn lại từng cấp lõi lọc (`0–100%`). *(Nếu $> 10$ cấp lõi, gộp vào 1 DP kiểu `Raw`).* |
| `25` | `filter_reset` | Enum (`0x04`) | RW | Lệnh reset tuổi thọ lõi lọc sau khi thay mới (`reset_f1`, `reset_f2`, ...). |
| `26` | `fault` | Bitmap (`0x05`) | RO | **Bit 0:** Hết nước/Áp thấp; **Bit 1:** Rò rỉ nước; **Bit 2:** Cháy khô/Quá nhiệt; **Bit 3:** Lỗi NTC nóng; **Bit 4:** Lỗi NTC lạnh; **Bit 5:** Lỗi cảm biến TDS/pH; **Bit 6:** Mất giao tiếp Main MCU; **Bit 7:** Cảnh báo lõi lọc đến hạn thay. |
| `101` | `eco_schedule` | Raw (`0x00`) | RW | *(Mở rộng)* Cấu hình lịch tắt nóng/lạnh ban đêm, vận hành cục bộ theo giờ `0x1C` ngay cả khi mất mạng. |

---

## 5. Chuẩn Giao tiếp Device $\leftrightarrow$ App Mobile (Kiến trúc Kép Dual-Channel)

Tuân thủ chính xác mô hình **Dual-Channel Architecture** và phân tách **3 lớp Token độc lập** theo tài liệu đặc tả dự án OEM:

1. **Khởi tạo & Xác thực 3 lớp Token:**
   - **Lớp 1 (Brand App JWT):** Do Backend thương hiệu cấp khi đăng nhập, lưu trong Android Keystore / iOS Keychain.
   - **Lớp 2 (Tuya Mobile SDK Session):** Backend trả về `TuyaUID` ẩn danh và `TuyaSecret` dẫn xuất HMAC-SHA256 để Mobile gọi `ThingHomeSdk.getUserInstance().loginWithUid(...)`. Native SDK tự duy trì và làm mới Session Token ngầm trong sandbox mã hóa.
   - **Lớp 3 (Tuya Cloud OpenAPI Token):** Chỉ tồn tại trên Backend (cache Redis $7100\text{s}$ kèm Distributed Lock), **tuyệt đối không trả xuống Mobile App**.
2. **Luồng Điều khiển (App $\rightarrow$ Thiết bị — Dual-Path Arbitration):**
   - App gọi duy nhất phương thức `ITuyaDevice.publishDps({"2": true})`.
   - Tuya SDK tự động phân xử đường truyền tối ưu theo thứ tự: **TCP LAN 6668** ($< 50\text{ ms}$) $\rightarrow$ **Cloud MQTT 8883** (nếu LAN timeout sau $1.5\text{s}$ hoặc dùng 4G/5G) $\rightarrow$ **BLE GATT** (nếu mất hoàn toàn Wi-Fi khi đứng gần máy).
   - **Nguyên tắc Confirm-State (Chống trạng thái giả):**
     `App gửi lệnh` $\rightarrow$ `ESP32 gửi 0x06 xuống Main MCU` $\rightarrow$ `Main MCU kiểm tra điều kiện an toàn rồi đóng Relay` $\rightarrow$ `Main MCU trả 0x07 Report DP` $\rightarrow$ `ESP32 báo lên Cloud/LAN` $\rightarrow$ `App nhận EventChannel (onDpUpdate) và cập nhật UI`. Nếu Main MCU từ chối (ví dụ do cạn nước), App nhận lại `switch_hot = false` kèm cờ lỗi trong `fault`.
3. **Luồng Dữ liệu Lịch sử & Chăm sóc Khách hàng (Thiết bị $\rightarrow$ Cloud $\rightarrow$ Backend):**
   - Dữ liệu TDS, pH, lưu lượng và tuổi thọ lõi được Tuya Cloud đẩy thời gian thực về Backend thương hiệu qua **Apache Pulsar MQ** (`pulsar+ssl://mqe.tuyasg.com:7285`, chế độ `Shared Subscription`).
   - Backend giải mã payload bằng AES-128 sử dụng 16 ký tự ở giữa của `AccessSecret` (`AccessSecret.Substring(8, 16)`), lưu trữ vào cơ sở dữ liệu nội bộ để vẽ biểu đồ lịch sử chất lượng nước dài hạn và tự động kích hoạt thông báo nhắc thay lõi / CRM bảo hành.

---

## 6. Checklist Bảo mật Phần cứng Flash & Firmware (Giai đoạn Post-R&D / Sản xuất)

Trong giai đoạn R&D hiện tại, **giữ mở Flash và cổng Debug (JTAG/UART Download)** để phục vụ phát triển và gỡ lỗi nhanh. Trước khi bước vào giai đoạn sản xuất thử nghiệm và sản xuất hàng loạt (PVT/MP), bắt buộc kích hoạt đầy đủ 6 hạng mục bảo mật phần cứng sau:

- [ ] **Secure Boot V2 (`RSA-3072` / `ECDSA`):** Ký số toàn bộ Bootloader và Application Firmware; ghi mã băm Public Key vào eFuse để ESP32 chỉ chạy firmware chính hãng.
- [ ] **Flash Encryption (`AES-256-XTS — Release Mode`):** Mã hóa toàn bộ bộ nhớ SPI Flash (mã nguồn firmware, chứng chỉ Root CA, Wi-Fi credential, `UUID/AuthKey`, `LocalKey`) để ngăn chặn đọc trộm (Flash Dump) và nhân bản phần cứng.
- [ ] **Khóa vĩnh viễn cổng Debug (eFuse Lock):** Vô hiệu hóa JTAG, USB-Serial/JTAG Debug và ROM Download Mode (hoặc chuyển sang Secure Download Mode).
- [ ] **Anti-Rollback Protection:** Kích hoạt bộ đếm `Secure Version` trong eFuse nhằm chặn tấn công hạ cấp firmware về phiên bản cũ chứa lỗ hổng.
- [ ] **Phân vùng OTA Kép (`ota_0` / `ota_1`) có Auto-Rollback:** Thiết lập cơ chế tự động quay về firmware cũ ổn định nếu bản cập nhật mới bị crash hoặc không kết nối được Tuya Cloud trong vòng **60 giây** sau khi khởi động.
- [ ] **Factory Provisioning & QR Mapping:** Xây dựng công cụ nạp tự động trên dây chuyền nhà máy để nạp `Firmware đã ký + License Tuya (UUID/AuthKey)` và ánh xạ tự động với tem QR bảo hành; tuyệt đối không lưu danh sách License dạng file text tự do trên máy tính xưởng.

---

## 7. Các Giải pháp Tối ưu Bổ sung Chuẩn Thương mại Nâng cao

Nhằm đưa độ ổn định của hệ thống vượt trên mặt bằng các thiết bị OEM phổ thông, firmware ESP32 tích hợp thêm **5 cơ chế kỹ thuật** sau:

### 7.1. Bộ lọc Throttling, Deadband & Device Shadow trên ESP32
- **Mục tiêu:** Tránh bão gói tin lên Cloud gây nghẽn Rate Limit của Tuya, tăng nhiệt độ chip và quá tải Apache Pulsar MQ ở Backend.
- **Cơ chế:** ESP32 duy trì bảng **Device Shadow trên RAM** và phân nhóm tần suất đẩy dữ liệu:
  - *Nhóm Khẩn cấp (Đẩy tức thời $< 500\text{ ms}$):* `switch`, `switch_hot`, `switch_cold`, `child_lock`, `fault`, `work_status`.
  - *Nhóm Cảm biến (Lọc Deadband + Chu kỳ):* Chỉ đẩy lên Cloud khi `TDS` thay đổi $\ge 3\text{ ppm}$, `pH` thay đổi $\ge 0.1$, `Nhiệt độ` thay đổi $\ge 1^\circ\text{C}$, hoặc theo chu kỳ tối thiểu **15–30 giây** khi đang lấy nước và **5–15 phút** ở trạng thái chờ.
  - Khi App gửi yêu cầu `Query DP`, ESP32 phản hồi tức thì từ RAM Shadow mà không gây tải UART sang Main MCU.

### 7.2. Giám sát Chéo & Tự Phục hồi (Cross-Watchdog Self-Healing)
- **Mục tiêu:** Tự động xử lý triệt để tình huống treo stack Wi-Fi do nhiễu EMI từ đóng cắt thanh nhiệt công suất lớn (500W–2000W) hoặc bơm tăng áp mà không cần khách hàng rút phích cắm điện.
- **Cơ chế:** Kết nối 1 đường GPIO điều khiển từ Main MCU vào chân `EN/RST` của ESP32:
  - Nếu Main MCU không nhận được `Heartbeat (0x01)` từ ESP32 trong **30 giây liên tục** $\rightarrow$ Main MCU kéo chân `RST` reset cứng ESP32 (quá trình lọc nước và bảo vệ nhiệt trên Main MCU vẫn hoạt động bình thường không gián đoạn).
  - Ngược lại, nếu ESP32 không nhận phản hồi từ Main MCU quá **15 giây** $\rightarrow$ ESP32 tự động kích hoạt **Bit 6** trong DP `fault` đẩy cảnh báo *"Lỗi giao tiếp bo mạch điều khiển"* lên App và hệ thống bảo hành.

### 7.3. Nâng cấp Firmware Kép Từ xa (Dual-MCU OTA + Pre-OTA Safety Hook)
- Hỗ trợ nâng cấp từ xa cho cả **ESP32** lẫn **Main MCU** ngay từ giai đoạn R&D:
  1. Cloud đẩy gói firmware mới của Main MCU xuống ESP32.
  2. ESP32 lưu toàn bộ file vào phân vùng Flash tạm, xác thực toàn vẹn bằng `CRC32/SHA256`.
  3. **Pre-OTA Safety Hook:** ESP32 gửi lệnh `0x0A` báo chuẩn bị OTA $\rightarrow$ Main MCU **bắt buộc ngắt toàn bộ thanh nhiệt nóng, block lạnh, bơm và van cấp nước** về trạng thái an toàn trước khi nhảy vào Bootloader nhận từng gói dữ liệu qua UART (`0x0B`). Nếu mất điện giữa chừng, Bootloader Main MCU giữ nguyên trạng thái để ESP32 truyền lại khi có điện.

### 7.4. Bộ đệm Dữ liệu Ngoại tuyến (Offline Ring-Buffer)
- Khi mất kết nối Internet/Wi-Fi, ESP32 lưu tạm các bản ghi quan trọng (tổng lượng nước tiêu thụ trong ngày, cảnh báo rò rỉ nước, sự kiện reset lõi lọc) kèm mốc thời gian nội bộ vào **Ring-Buffer (RAM/NVS)**.
- Khi có mạng trở lại, ESP32 tự động đồng bộ bù tuần tự lên Cloud để biểu đồ sử dụng nước trên App và dữ liệu CRM không bị đứt gãy.

### 7.5. Chế độ Kiểm thử Dây chuyền Sản xuất (Factory Test Mode)
- Tích hợp sẵn lệnh kích hoạt **Factory Test Mode** qua UART từ Main MCU (hoặc tổ hợp phím cứng) phục vụ QC nhà máy:
  - ESP32 tự quét SSID chuẩn của xưởng sản xuất (ví dụ `FACTORY_TEST_AP`) và đo cường độ tín hiệu sóng vô tuyến (`RSSI >= -65 dBm`) để phát hiện sớm lỗi hàn ăng-ten PCB hoặc suy hao sóng do vỏ kim loại.
  - Trả kết quả `PASS/FAIL` kèm giá trị RSSI về Main MCU hiển thị trực tiếp lên màn hình máy lọc nước.

---

## 8. Ràng buộc Kỹ thuật Cứng cho AI Coding Agent & Đội Phát triển

Khi sinh mã nguồn, thiết kế module hoặc kiểm thử cho dự án này, các quy tắc sau là **bắt buộc (Non-Negotiable Constraints)**:

1. **Firmware Base:** Luôn xây dựng trên API của `TuyaOS` (nền ESP-IDF), không viết lại stack MQTT/Pairing độc lập.
2. **State Truthfulness:** ESP32 không bao giờ tự phản hồi trạng thái `ON/OFF` giả lên App trước khi nhận được gói tin xác nhận `0x07 (Report DP)` từ Main MCU.
3. **Protocol Isolation:** Không hạ cấp LAN protocol xuống v3.3; luôn thực thi `AES-128-GCM` (v3.4/v3.5) và tắt Wi-Fi EZ Mode trên cấu hình Production.
4. **Flash Wear-Leveling:** Không ghi dữ liệu lưu lượng nước hoặc dữ liệu thay đổi liên tục vào NVS Flash mỗi giây; chỉ ghi định kỳ hoặc qua cơ chế cache trên RAM.
5. **UART Non-Blocking & Integrity:** Bộ parser UART trên ESP32 phải xử lý theo Ring-Buffer + State Machine phi đồng bộ (non-blocking), kiểm tra chặt `Header (0x55 0xAA)`, `Length` và `Checksum`, có cơ chế Timeout và Retry tối đa 3 lần cho các lệnh điều khiển `0x06`.
6. **Safety First on OTA:** Luồng OTA cho cả ESP32 và Main MCU đều phải kích hoạt `Pre-OTA Safety Hook` yêu cầu Main MCU tắt toàn bộ tải gia nhiệt/làm lạnh trước khi tiến hành nạp hoặc reboot.