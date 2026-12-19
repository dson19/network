# Review Space Squadron · 19/12/2026

**Phạm vi** — Đối chiếu 17 chức năng với [report tổng](report/report.pdf) và 22 lệnh, 14 loại event với [đặc tả giao thức](SpaceSquadron_Protocol.pdf). Đã kiểm tra biên dịch server và client trên Ubuntu 20.04 với GCC 9.4. Chưa chạy ứng dụng.

## Điểm còn cần lưu ý

[flush_out()](../src/TCP_Server/loop.c#L72) có thể còn dữ liệu khi gặp `EAGAIN`. Nếu đóng ngay khi thay phiên, tắt server hoặc xử lý dòng quá dài, thông báo cuối có thể mất. Đây là rủi ro khi client đọc chậm, chưa xác nhận khi chạy.

## Đối chiếu 17 chức năng

| Mục | Kết quả đối chiếu | Mã chính |
|---|---|---|
| 1. Truyền dòng | Server ghép dòng phân mảnh, tách nhiều dòng, giới hạn 65.536 byte kể cả CRLF. | `linebuf.c`, `dispatch.c` |
| 2. I/O server | `poll`, non-blocking, xử lý gửi từng phần, buffer mặc định 256 KiB. | `loop.c` |
| 3. Log | Có thời điểm, kết quả, che mật khẩu, ghi ID trận, đội thắng và lý do. | `log.c`, `match.c` |
| 4. Quản lý tài khoản | Đăng ký không tự đăng nhập, đổi mật khẩu giữ phiên. | `session.c`, `storage.c` |
| 5. Phiên | Có thay phiên, logout giữ TCP, tự kết nối lại và tiếp tục trận. | `session.c`, `main.cpp` |
| 6–7. Tạo và xóa đội | Ba slot, kiểm tra quyền và tên Unicode, báo thành viên khi xóa. | `team.c` |
| 8. Danh sách đội | Server trả toàn bộ danh sách hoặc `9001` nếu quá dài. Client chia trang hiển thị. | `team.c`, `Lobby.qml` |
| 9–10. Xin vào, duyệt và xóa thành viên | Kiểm tra đội trưởng, đội đầy, yêu cầu trùng, cấm tự xóa, chọn lại đội trưởng theo slot. | `team.c`, `Lobby.qml` |
| 11–12. Thách đấu và bắt đầu | Kiểm tra quy mô, hướng gửi, chấp nhận, hủy, reset trận. | `challenge.c`, `match.c` |
| 13–14. Mua giáp và vũ khí | Khớp giá, giới hạn, thay lớp giáp và mua toàn bộ hoặc từ chối. GUI mua từng món, server hỗ trợ `qty`. | `ship.c`, `Shop.qml` |
| 15. Sửa tàu | Trừ coin theo HP thực hồi, tối đa 1000 HP. | `ship.c` |
| 16. Tấn công | Kiểm tra lượt, mục tiêu, chỉ số, đạn và sát thương. Nạp được ngoài lượt. Giấu coin, kho và băng của đối thủ. | `ship.c`, `match.c`, `Battle.qml` |
| 17. Kết quả | Có `ELIMINATED`, `FORFEIT`, thống kê sát thương thực, giữ thành viên online sau trận. | `match.c`, `team.c` |

Client dùng dữ liệu từ đăng nhập và event để cập nhật giao diện. Không thấy GUI gọi riêng `WHOAMI` và `GAME_STATE`. Server có cả hai lệnh. Report không yêu cầu nút riêng cho từng lệnh.

## Hàm trong lecture và ngoại lệ

Các bản lecture là tài liệu tóm tắt. Phân biệt giữa hàm được nêu đích danh, kỹ thuật đã học và thư viện ngoài. Không có căn cứ để coi mọi hàm libc là đã được dạy. Bảng dưới tập trung vào API do nhóm trực tiếp gọi, không tính nội bộ cJSON và Qt.

| Nhóm | Căn cứ và khuyến nghị |
|---|---|
| C và file | Lec01 có cấp phát, con trỏ, struct, `fopen`, `fgets`, `fprintf`, `fread`, `fwrite`, `open/read/write/close`. Các hàm như `memmove`, `memcpy`, `snprintf`, `strtol` là C chuẩn nhưng không thấy nêu tên trong Lec01. Giữ khi cần thao tác buffer hoặc kiểm tra số, tránh tự viết lại. |
| TCP | Lec03–04 có chuyển địa chỉ, thứ tự byte, `socket/bind/listen/accept/connect/send/recv`, tùy chọn socket và `MSG_NOSIGNAL`. Giữ tầng socket C. `getsockopt` kiểm tra `SO_ERROR` giúp client biết kết quả connect không chặn. |
| Đồng thời | Lec05 có `pthread_create`, `pthread_cond_wait`, mutex, đánh thức và thu hồi luồng. Report yêu cầu hai worker và luồng ghi FIFO, nêu rõ `pthread_join`. Giữ mô hình này. |
| I/O | Lec06–07 có `poll`, `POLLIN/POLLOUT`, `fcntl`, `O_NONBLOCK`. Giữ cách tính timeout gần nhất bằng quét trận. Không cần thêm heap, heartbeat hoặc idle timeout 60 giây. Report dòng 142 và 598 cho phép giữ kết nối rảnh. |

### Ngoại lệ có lý do để giữ

- **Qt Quick, QSocketNotifier, QTimer, QJsonDocument** — report chỉ định Qt 5.12. Qt quản lý GUI, thông báo socket sẵn sàng và JSON client. Các lời gọi socket Linux nằm trong `net.c`.
- **cJSON** — server cần đọc và tạo JSON lồng nhau, chuỗi escape và mảng. Tự tách chuỗi sẽ làm phần giao thức phức tạp hơn. Thư viện đã kèm mã và giấy phép.
- **OpenSSL libcrypto** — `auth.c` dùng `RAND_bytes`, `PKCS5_PBKDF2_HMAC`, `EVP_sha256`, `CRYPTO_memcmp`, `OPENSSL_cleanse` cho salt, băm, so sánh và xóa dữ liệu tạm. Report yêu cầu hash và salt. Không tự cài thuật toán. Kết nối TCP hiện không mã hóa mật khẩu khi truyền.
- **Thời gian và lưu file** — `clock_gettime` dùng đồng hồ đơn điệu cho 30/120 giây, thời gian thực cho deadline gửi client. `rename` được report yêu cầu. `mkstemp`, `fdopen`, `fflush`, `fsync` hỗ trợ ghi file tạm an toàn. `flock` chỉ cần nếu muốn ngăn hai server cùng ghi một file.
- **`eventfd`, `signalfd`, `pthread_sigmask`** — không thấy nêu tên trong lecture. Dùng để đánh thức `poll` khi có kết quả và xử lý dừng server tại luồng chính. Đây là lựa chọn Linux, không bắt buộc theo report. Giữ nếu ưu tiên ít mã và giải thích rõ ngoại lệ. Đổi sang pipe hoặc signal handler vẫn cần kỹ thuật ngoài ví dụ lecture và phải xử lý tình huống đánh thức bị bỏ lỡ.

Khi chuẩn bị nộp, nên cập nhật trạng thái trong `PLAN.md` và `PENDING.md`. Các ghi chú về rương, mã `9002` và tự ngắt kết nối rảnh sau 60 giây không còn phù hợp với report hiện tại.
