---
name: phase-gate-execution
description: >-
  Use this skill when implementing, reviewing, or verifying any development phase
  (Phase 0 through Phase 5) of the ESP32 RO Smart IoT Tuya project to enforce
  strict module scope, Zero Breaking Changes, and 100% Gate PASS verification.
---

# Quy Trình Triển Khai & Nghiệm Thu Theo Gate PASS

Sử dụng quy trình này mỗi khi người dùng yêu cầu triển khai một Phase mới hoặc nghiệm thu hạng mục trong kế hoạch dự án.

## Bước 1: Xác Định Đúng Phase & Khóa Phạm Vi (Strict Scope)
1. Đọc mục Phase tương ứng trong [KẾ HOẠCH TRIỂN KHAI FIRM ESP RO SMART IOT TUYA THEO TỪNG GIAI ĐOẠN.md](../../../docs/K%E1%BA%BE%20HO%E1%BA%A0CH%20TRI%E1%BB%82N%20KHAI%20FIRM%20ESP%20RO%20SMART%20IOT%20TUYA%20THEO%20T%E1%BB%AANG%20GIAI%20%C4%90O%E1%BA%A0N.md).
2. Xác nhận **Làm trong Phase X** và **Không làm trong Phase X**:
   - Tuyệt đối không tự ý sửa các module thuộc Phase trước đã PASS Gate (Zero Breaking Changes).
   - Không viết trước logic của Phase sau khi Phase hiện tại chưa khép kín.

## Bước 2: Đối Chiếu Hợp Đồng Kiến Trúc & Giao Thức
1. Kiểm tra sơ đồ luồng và ranh giới module tại [TÓM TẮT CHI TIẾT LUỒNG LOGIC HOẠT ĐỘNG ESP RO IOT TUYA.md](../../../docs/T%C3%93M%20T%E1%BA%AET%20CHI%20TI%E1%BA%BET%20LU%E1%BB%92NG%20LOGIC%20HO%E1%BA%A0T%20%C4%90%E1%BB%98NG%20ESP%20RO%20IOT%20TUYA.md).
2. Nếu Phase liên quan đến UART (Phase 2, 3, 4, 5), đọc kỹ [ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md](../../../docs/%C4%90%E1%BA%B6C%20T%E1%BA%A2%20GIAO%20TH%E1%BB%A8C%20UART%20ESP32%20-%20MAIN%20MCU.md).

## Bước 3: Triển Khai Cuốn Chiếu Theo Checklist
1. Chia công việc theo đúng các nhóm hạng mục (`A`, `B`, `C`, ...) của Phase hiện tại.
2. Code gọn gàng, đặt tên nhất quán theo cấu trúc cây thư mục đã chốt trong Mục I.3.
3. Không để mã stub chắp vá gây lỗi biên dịch hoặc rò rỉ tài nguyên (RAM/Mutex/Queue).

## Bước 4: Kiểm Thử Định Lượng & Xác Nhận Gate PASS
1. Thực thi toàn bộ kịch bản kiểm thử `TC-x.y` của Phase (chạy `pytest` với Simulator, build kiểm tra `0 Error` với Firmware ESP32, hoặc lập hướng dẫn test phần cứng rõ từng bước nếu cần thao tác trên kit thật).
2. Đối chiếu từng dòng trong bảng **Tiêu Chí PASS (Gate X)**:
   - Nếu còn bất kỳ tiêu chí nào chưa đạt: sửa dứt điểm trước khi báo xong.
   - Chỉ đề xuất chuyển sang Phase tiếp theo khi toàn bộ Checklist và Gate X đạt 100%.
