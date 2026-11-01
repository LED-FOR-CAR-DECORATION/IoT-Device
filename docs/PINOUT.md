# Bảng chân ESP32 LED — cập nhật 30/10/2026

Đối chiếu `include/pin_definitions.h`, LedDriver, CarSignalService, VehicleOutputs
và main.cpp. Áp dụng **ESP32 gốc / WROOM-32 hoặc WROOM-32E**, board PlatformIO
`esp32dev`, LED HUB75 64×32. Không áp dụng nguyên bảng cho C3, S3, WROVER/PSRAM.
Số bên dưới là **GPIO**, không phải số thứ tự chân trên hàng header.
Chưa xác nhận model/số chân board vật lý; cần đối chiếu nhãn trước khi đấu.

## Chân đang dùng

| GPIO | Tên trong code | Thiết bị / chức năng | Chiều từ ESP32 |
|---|---|---|---|
| 25 | PIN_HUB75_R1 | HUB75 R1 | Out |
| 26 | PIN_HUB75_G1 | HUB75 G1 | Out |
| 27 | PIN_HUB75_B1 | HUB75 B1 | Out |
| 14 | PIN_HUB75_R2 | HUB75 R2 | Out |
| 12 | PIN_HUB75_G2 | HUB75 G2; strapping pin | Out |
| 13 | PIN_HUB75_B2 | HUB75 B2 | Out |
| 23 | PIN_HUB75_A | HUB75 địa chỉ A | Out |
| 19 | PIN_HUB75_B | HUB75 địa chỉ B | Out |
| 5 | PIN_HUB75_C | HUB75 địa chỉ C; strapping pin | Out |
| 17 | PIN_HUB75_D | HUB75 địa chỉ D | Out |
| 4 | PIN_HUB75_LAT | HUB75 latch | Out |
| 15 | PIN_HUB75_OE | HUB75 output enable; strapping pin | Out |
| 16 | PIN_HUB75_CLK | HUB75 clock | Out |
| 32 | PIN_E_STOP | Nút E-Stop active LOW, nối nút về GND | In, pull-up nội |
| 0 | PIN_FACTORY_RESET | Nút BOOT có sẵn; giữ 5 giây khi đang chạy để reset | In, pull-up nội |
| 21 | PIN_CAN_TX | SN65HVD230 CTX / TXD | Out |
| 22 | PIN_CAN_RX | SN65HVD230 CRX / RXD | In |
| 18 | PIN_BUZZER | Điều khiển buzzer active qua transistor/driver | Out, HIGH = kêu |
| 34 | PIN_LDR | Điểm giữa cầu chia áp LDR, ADC1 | Analog in, không có pull-up nội |

Tổng **19 GPIO được gán**, không có chân trùng. Code có `static_assert` kiểm tra
trùng chân khi build. `PIN_HUB75_E = -1` là không dùng, không phải một GPIO.
Không đổi pin CAN LED sang GPIO4/5: hai chân đó đã dùng cho panel.

## Chân còn trống trong code

| GPIO / nhãn thường gặp | Khả năng sử dụng | Gợi ý |
|---|---|---|
| **33 / D33** | Input/output, ADC1; không bị ngoại vi hiện tại chiếm | Lựa chọn tốt nhất nếu thêm một output/nút/cảm biến |
| **35 / D35** | Chỉ input, ADC1; không có pull-up/down nội | Cảm biến analog/nút có điện trở ngoài |
| **36 / VP / SVP** | Chỉ input, ADC1; không có pull-up/down nội | Cảm biến analog; kiểm tra hạn chế interrupt/sleep theo datasheet |
| **39 / VN / SVN** | Chỉ input, ADC1; không có pull-up/down nội | Cảm biến analog; kiểm tra hạn chế interrupt/sleep theo datasheet |
| **2 / D2** | Input/output nhưng là strapping pin, có thể nối LED trên board | Chỉ dùng sau khi kiểm tra mạch boot và LED onboard |

Kết luận: **5 GPIO chưa được gán**, nhưng không phải 5 output tự do:
**1 output/input thuận tiện (33), 3 input-only (35/36/39), 1 chân có điều kiện (2)**.
Nếu đổi sang panel 64×64 cần địa chỉ E; có thể cân nhắc GPIO33 nhưng phải cập nhật
toàn bộ cấu hình panel trước, khi đó không còn GPIO33 dự phòng.

## Chân giữ riêng hoặc không sử dụng

| Chân | Lý do |
|---|---|
| GPIO1 / TX0, GPIO3 / RX0 | Giữ cho USB-UART, nạp firmware, Serial Monitor; không tính là chân rảnh thông thường |
| GPIO6–11 | Kết nối bộ nhớ Flash trên nhiều module ESP32 gốc; không gắn ngoại vi |
| GPIO37/38 | Không được đưa ra chân sử dụng trên WROOM-32 thông thường |
| GPIO20/24/28–31 | Không có GPIO tương ứng trên ESP32 gốc |
| EN / RST | Reset chip, không phải GPIO |
| 3V3 / 5V / VIN / GND | Chân nguồn, không phải GPIO |

GPIO0/2/5/12/15 được lấy mẫu khi boot: không thêm mạch kéo sai mức tại reset.
Đặc biệt mạch ngoài kéo GPIO12 lên HIGH khi boot có thể khiến cấu hình điện áp
Flash không đúng. GPIO16/17 trong bảng chỉ được coi là dùng được với WROOM;
board WROVER có PSRAM có thể chiếm hai chân này.

## Đấu phần cứng mới

**CAN:** 3V3 → VCC SN65HVD230; GND chung; TX21 → CTX; RX22 ← CRX.
CAN_H ↔ CAN_H và CAN_L ↔ CAN_L với module phía phát. Bus có 120 Ω mỗi đầu,
kiểm tra điện trở trên module trước khi thêm.

**LDR:** `3V3 → LDR → [GPIO34] → điện trở 10 kΩ → GND`.
Với cách đấu này, ánh sáng tăng làm giá trị ADC tăng. Không đưa 5 V vào ADC.
LDR mặc định **tắt trong cấu hình** khi chưa có cảm biến; bật bằng BLE
`{"command":"vehicle_config","ldr_enabled":true}` sau khi đấu.
Khi bật, LDR ghi đè mức sáng thủ công, được lọc và ánh xạ khoảng 20–180/255.

**Buzzer:** GPIO18 điều khiển ngõ vào driver tương thích 3.3 V hoặc transistor;
cấp nguồn buzzer đúng điện áp định mức và nối GND chung. Firmware dùng **active
buzzer** (HIGH/LOW), không phát tone cho passive piezo. Không cấp tải buzzer có
dòng lớn trực tiếp từ GPIO. Với buzzer điện từ dùng transistor, thêm diode bảo vệ
phù hợp. Buzzer không có chiều RX/TX và không chiếm chân CAN.

## ESP32 phát Kan_sim

Board phát độc lập chỉ dùng **TX GPIO18 / RX GPIO19** và USB Serial theo cấu hình
sender `esp32dev` hiện tại. Các chân đó không xung đột với LED vì ở **hai board
khác nhau**. C3 cần cấu hình board/USB riêng, không lấy bảng WROOM này để đấu C3.

Nguồn đối chiếu giới hạn phần cứng:
- [ESP32-WROOM-32 datasheet — Espressif](https://documentation.espressif.com/esp32-wroom-32_datasheet_en.html)
- [ESP32 GPIO reference — Espressif](https://github.com/espressif/esp-idf/blob/master/docs/en/api-reference/peripherals/gpio/esp32.inc)
