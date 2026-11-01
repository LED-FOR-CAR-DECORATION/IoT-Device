# Nhận CAN từ Kan_sim / ACC

Firmware LED mặc định khởi tạo TWAI ở NORMAL, 500 kbit/s, TX GPIO21 và RX GPIO22.
Không dùng GPIO4/5 trên LED: hai chân đó đã dành cho HUB75. NORMAL cung cấp ACK
cho ESP32 phát; firmware LED không gửi application frame.

## Đấu nối hai ESP32

| SN65HVD230 phía LED | ESP32 LED |
|---|---|
| VCC | 3V3 (không dùng 5V) |
| GND | GND |
| CTX / TXD | GPIO21 |
| CRX / RXD | GPIO22 |

Phía phát Kan_sim vẫn dùng TX GPIO18 → CTX, RX GPIO19 ← CRX. Nối H ↔ H, L ↔ L,
GND chung giữa hai module. Hai đầu bus cần mỗi đầu một điện trở 120 Ω giữa H/L;
không thêm nếu module đã có sẵn. Tắt toàn bộ nguồn trước khi đo; cả bus có đủ
hai điện trở thường đo khoảng 60 Ω. Dùng dây H/L xoắn đôi, transceiver active.

## Nạp và chạy

```powershell
cd D:\SEP\IoT-Device
pio run -e esp32dev
pio run -e esp32dev -t upload --upload-port COM8
pio device monitor --port COM8 --baud 115200
```

COM8 chỉ là ví dụ. Chọn đúng board LED. Nạp environment sender của Kan_sim
cho board phát riêng (không nạp receiver lên board LED vì sẽ mất chương trình LED).

```powershell
cd D:\SEP\Kan_sim
python tools/acc_bridge.py --port COM7
# Hoặc đóng bridge ACC trước rồi test bằng lệnh thủ công:
python tools/simulator.py --port COM7
```

## Frame và trạng thái

Chỉ nhận standard data frame ID `0x321`, DLC 8, version byte0 = 1.
Byte1: bit0–1 turn (0 off, 1 left, 2 right, 3 hazard), bit2 reverse, bit3 legacy brake (được bỏ qua).
Byte2–3 speed uint16 little endian theo 0.1 km/h, 0–2000. Byte4 counter;
byte5–7 và bit4–7 byte1 phải bằng 0. Frame extended/RTR/sai version/reserved/
speed bị bỏ qua, không làm mới timeout. Counter chỉ chẩn đoán, không chống replay.
Giao thức này là test riêng, không giải mã Hyundai i10 và không nối bus test vào xe.

Khởi động: UNKNOWN. Nhận hợp lệ: log `[CAR_SIG] CAN turn=... reverse=...
speed=... counter=...`. Quá 500 ms không có frame hợp lệ: UNKNOWN,
bỏ toàn bộ override ô tô và trả về hiệu ứng nền. Không suy mất CAN thành xe dừng.
Frame hợp lệ trở lại tự khôi phục. Mất ACC/USB có thể thêm độ trễ watchdog phía
sender trước khi ngừng CAN (xem Kan_sim/docs/ACC.md).

## Hiển thị, buzzer và cấu hình hiện tại

Đã chuyển sang 5 slot: **Idle / Left / Right / Hazard / Reverse**.
Ưu tiên Hazard > Reverse > Left/Right > Idle; E-Stop và Power OFF ưu tiên cao hơn.
Bỏ hiệu ứng phanh và STOP; tốc độ 0 dùng Idle, tốc độ chỉ dùng cho buzzer.
Xem [5 slot và lệnh BLE](VEHICLE_SLOTS.md) và [bảng chân đầy đủ](PINOUT.md).

- RESET hoặc mất CAN: Idle (mode 8).
- LEFT/RIGHT/HAZARD: slot tương ứng.
- REVERSE ON: Reverse; thêm HAZARD vẫn Hazard; thêm LEFT khi đang R vẫn Reverse.
- SPEED 65 liên tục 2 giây: buzzer ngắt quãng; SPEED 55: tắt.
- BRAKE của sender cũ không làm thay đổi LED/buzzer.
- E-Stop: tắt màn hình và buzzer; LED Power OFF không tắt cảnh báo tốc độ.

Serial L/R/H/S/0 và ? là fallback khi không có CAN mới. Mode 0–7 là preview
legacy; dùng mode 8 để phát Idle theo bộ mẫu slot khi không có tín hiệu ưu tiên.
