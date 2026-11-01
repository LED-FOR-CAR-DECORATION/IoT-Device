# 5 slot LED trang trí và buzzer tốc độ

Đặc tả áp dụng: Idle, Left, Right, Hazard, Reverse; **không sử dụng phanh**.
Ưu tiên: E-Stop → Power OFF → Hazard → Reverse → Left/Right → Idle.
Tốc độ chỉ điều khiển buzzer, không tạo slot Stop hoặc làm đổi nhịp hoạt ảnh.
Xem [bảng chân](PINOUT.md) trước khi đấu.

## Bộ mẫu giới hạn và lưu Flash

Mỗi slot chỉ nhận preset ID **0 hoặc 1** đã có trong firmware:

| Slot | Preset 0 mặc định | Preset 1 |
|---|---|---|
| idle | Mascot xe xanh 2 frame hiện có | Biến thể silhouette cyan của mascot |
| left | Chevron vàng chạy sang trái | Ba chevron trái nét mảnh nhấp nháy |
| right | Chevron vàng chạy sang phải | Ba chevron phải nét mảnh nhấp nháy |
| hazard | Hai phía chevron mở rộng | Hai phía chevron nét mảnh đồng thời |
| reverse | Chevron trắng chạy lên | Ba chevron trắng đồng thời |

Slot thường là mode **8 (`VEHICLE_SLOTS`)**. Mỗi lần thực sự đổi slot hoặc đổi
mẫu của slot đang phát, chạy lại từ frame đầu. CAN lặp cùng trạng thái không
restart. Hết tín hiệu thì chọn trạng thái còn hiệu lực, hoặc về Idle. Vận tốc 0
vẫn Idle nếu không có tín hiệu. Quá 500 ms mất CAN → Idle, buzzer tắt.

Để phù hợp Flash 4 MB / SPIFFS 128 KB mà vẫn giữ hai phân vùng OTA 1920 KB,
ảnh/mẫu được đóng trong firmware, **không nhân bản dữ liệu RGB565 cho 5 slot**.
SPIFFS chỉ lưu manifest lựa chọn 5 byte, hai bank cho mỗi slot; NVS lưu bank
được commit. Nạp lựa chọn mới: ghi bank không hoạt động → đọc kiểm tra checksum
→ commit con trỏ NVS → cập nhật RAM. Mất nguồn/lỗi ghi trước commit giữ bank cũ.
Thiếu/hỏng manifest được commit → dùng preset 0 an toàn. Đây là các slot logic,
không phải năm phân vùng Flash độc lập. Không ghi Flash khi CAN đổi trạng thái.

Các đường upload/Drawing/Marquee cũ giữ nguyên để **preview DIY**, không bổ sung
mẫu tùy ý vào catalogue slot. Mode 0–7 vẫn có nghĩa cũ; tín hiệu CAN ưu tiên vẫn
ghi đè preview. Hết tín hiệu sẽ trở về preview nếu người dùng đã chủ động chọn
mode cũ. Chọn mẫu bằng `slot_select` hoặc gửi `{"mode":8}` để trở lại chế độ 5 slot.
Lần nâng cấp đầu tự chuyển về mode 8; những lần sau giữ mode/power/brightness
đã lưu. Không reset các mẫu đã chọn khi khởi động lại.

## BLE JSON mới

Gửi qua Control characteristic hiện có, nhận JSON qua Status notify. Các lệnh
sau đã có ở firmware; màn hình chọn slot/config buzzer trên mobile chưa được
thêm trong thay đổi này. Client có thể dùng BLE inspector để thử trước.

```json
{"command":"slot_catalog","request_id":"1"}
{"command":"slot_select","slot":"left","preset":1,"request_id":"2"}
{"command":"vehicle_config","speed_limit_kmh":60,"ldr_enabled":true,"request_id":"3"}
{"command":"emergency_stop","active":true}
{"command":"emergency_stop","active":false}
{"mode":8}
```

`slot_catalog` trả `slots` (các lựa chọn đã lưu), `allowed_presets:[0,1]`, giới hạn
tốc độ và trạng thái LDR. `slot_select` từ chối slot/preset ngoài whitelist;
lỗi lưu không đổi lựa chọn cũ. Trả trường `error` nếu thất bại; client phải kiểm
tra phản hồi trước khi báo thành công. `request_id` được echo. JSON notify dài
có thể chia thành nhiều mảnh MTU; client cần ghép lại.

E-Stop app và nút vật lý được OR: nhả app không vô hiệu nút vật lý vẫn đang giữ.
E-Stop luôn chấp nhận cả khi OTA busy. Software E-Stop là trạng thái tạm, không
lưu qua reboot; nếu nút vật lý đang giữ, màn hình vẫn bị khóa khi khởi động.

## Buzzer

Mặc định giới hạn 60 km/h. Vượt giới hạn **liên tục 2 giây** → 250 ms kêu,
750 ms nghỉ. Khi giảm tới `limit - 5 km/h` hoặc thấp hơn → tắt. Trước khi đủ 2
giây mà tốc độ trở về không vượt giới hạn thì thời gian chờ bị hủy. Đổi giới
hạn cũng bắt đầu lại thời gian chờ. Mất CAN/E-Stop tắt ngay theo chu kỳ xử lý.
Power OFF chỉ tắt LED, **không** tắt cảnh báo tốc độ khi hệ thống còn nguồn.

Giới hạn cấu hình **6–195 km/h** vì protocol test chỉ mang tới 200 km/h.
Lưu giới hạn và LDR trong một NVS word để tránh cấu hình nửa chừng khi mất nguồn.
Mặc định LDR disabled tới khi đấu cảm biến. Bật LDR thì độ sáng hiệu dụng được
LDR quyết định; mức sáng thủ công vẫn được lưu để dùng khi tắt LDR.

Tác vụ VehicleIO chạy chu kỳ 5 ms, ưu tiên cao hơn render trên core 1, xử lý
E-Stop, buzzer, lấy mẫu LDR; không chờ main loop Wi-Fi/MQTT. Mục tiêu blanking
<100 ms cần đo trên board thực (nhiễu, tải DMA, flash erase và driver ngoài có thể
ảnh hưởng). Không khẳng định độ trễ phần cứng chỉ từ build/test logic.

Factory reset xóa `vehicle_slots`, `vehicle_cfg` và SPIFFS, phục hồi preset 0,
mode 8, giới hạn 60, LDR disabled. Tín hiệu xe được lấy lại từ CAN mới.

## Kiểm tra

```powershell
python tools/check_vehicle_policy.py
pio run -e esp32dev
pio test -e esp32dev-can-test --without-uploading --without-testing
```

Script đầu chạy các assertion bằng constant evaluation của C++ compiler ESP32:
priority, decoder, bỏ qua brake cũ, timeout, dwell/hysteresis buzzer, E-Stop,
mất CAN, đổi limit và wrap millis. Lệnh test cuối chỉ build Unity; muốn thực thi
Unity phải nạp board riêng. Thử phần cứng: lần lượt bật Left/Right/Reverse/Hazard,
đổi mẫu đúng/sai, cắt USB giữa chọn mẫu và reboot, giữ E-Stop, tắt LED lúc vượt tốc,
thay ánh sáng LDR, kiểm tra chọn mẫu/config vẫn giữ sau reboot và reset.
