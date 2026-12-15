# Review Space Squadron · 15/12/2026

**Kết luận** — Đã có triển khai cho cả 17 chức năng trong [report](report/report.tex), đủ 22 lệnh và 14 loại event ở server. Chưa khớp hoàn toàn về lưu tài khoản, thứ tự event khi bắt đầu trận và một số trường hợp biên. Phần mạng bám sát lecture.

Phạm vi gồm mã dùng để chạy trong `Project/src`, cấu hình, build và tài liệu liên quan. Lấy bản TeX làm chuẩn, đối chiếu với 9 bản Markdown trong [lecture](../../lecture/). Các thư mục HW, bản mẫu và công cụ vẽ sơ đồ không thuộc chương trình cần chấm. Có triển khai không đồng nghĩa với chắc chắn đạt 29 điểm.

## Những điểm cần xử lý

### 1. File tài khoản chưa đủ để khôi phục dữ liệu

Report dòng 518–527 mô tả một file bốn cột. [storage.c](../src/TCP_Server/storage.c#L119) còn đọc `accounts.txt.meta` để lấy số vòng PBKDF2 và trạng thái khóa. Thiếu file này, `load_text()` mặc định 100000 vòng, kể cả khi cấu hình khác.

Đã thử trong thư mục tạm với 1000 vòng. Tạo tài khoản, đăng nhập thành công, dừng server, chỉ giữ file tài khoản chính rồi khởi động lại. Cùng mật khẩu nhận `3003`. Với tài khoản mặc định 100000 vòng, riêng sai lệch này không xảy ra.

**Đề xuất** — Nếu chỉ cần dữ liệu mới của đồ án, dùng một số vòng cố định, ghi rõ trong report và giữ bốn cột. Nếu cần giữ tài khoản cũ, tiếp tục lưu và sao lưu metadata cùng file chính cho tới khi chuyển đổi xong. Không xóa dữ liệu cũ.

### 2. Luồng ghi file khác thiết kế

Report dòng 525 giao luồng chính tạo bản cập nhật, chờ ghi thành công rồi cập nhật RAM. Thực tế [pool.c](../src/TCP_Server/pool.c#L225) lấy từng việc từ hàng đợi FIFO. Luồng ghi sửa danh sách `Account` dưới mutex, ghi file tạm, đổi tên và hoàn tác nếu lỗi. Luồng chính quản lý `User` riêng. Worker đọc thông tin đăng nhập có thể phải chờ ghi đĩa. Sau ba lần lỗi ghi liên tiếp cho một việc, server chuyển sang chỉ đọc.

**Ít thay đổi nhất** — Nếu được sửa report, mô tả đúng vai trò hai danh sách và luồng ghi. Nếu phải giữ nguyên report, chuyển việc tạo bản cập nhật về luồng chính. Giữ quy tắc chỉ trả thành công sau khi lưu và kiểm thử trường hợp ghi thất bại.

### 3. Danh sách hợp lệ có thể trả lỗi nội bộ

[team.c](../src/TCP_Server/team.c#L204) đưa cả danh sách vào một response. [dispatch.c](../src/TCP_Server/dispatch.c#L148) thay response dài hơn 8190 byte trước CRLF bằng `9001`. Đã thử với từng tài khoản `p000`, `p001`, … tạo đội `T000`, `T001`, … và giữ mọi kết nối. 84 đội còn đọc được, đội thứ 85 làm `TEAM_LIST` trả `9001`. Ngưỡng thay đổi theo độ dài dữ liệu. Hai danh sách xin vào và thách đấu có cùng rủi ro.

**Đề xuất** — Với demo nhỏ, nêu giới hạn và bổ sung trường hợp lỗi vào đặc tả. Nếu cần liệt kê đầy đủ ở quy mô lớn, thống nhất cách phân trang trước khi sửa giao thức. Không tự cắt bớt danh sách.

### 4. Hủy thách đấu sau khi đã phát lượt đầu

Report dòng 95 mô tả hủy các lời khác trước khi phát `MATCH_START`. Đã thử A gửi B và C, B chấp nhận, A bắt đầu với B. A nhận response rồi `MATCH_START → TURN_START → CHALLENGE_CANCELLED`. [team.c](../src/TCP_Server/team.c#L346) gọi [match_start()](../src/TCP_Server/match.c#L142) phát cả hai event trước khi gọi `cancel_all()`.

Nếu giữ thứ tự trong report, chỉ phát hai event trận sau khi tạo trận thành công, trả response và hủy lời khác. Tránh hủy trước khi biết có tạo được trận hay không.

### 5. Hai giới hạn của việc gửi và nhận dòng

- [loop.c](../src/TCP_Server/loop.c#L74) giữ phần chưa gửi khi socket tạm thời chưa ghi được. Đường thay phiên, shutdown và dòng quá dài gọi `conn_close()` ngay sau lần gửi. Nếu còn byte trong buffer ứng dụng, client có thể mất thông báo cuối và tự đăng nhập lại. Đây là rủi ro đọc từ code, chưa tái hiện với client chậm. Nếu cần bảo đảm gửi hết trước khi đóng, chờ `POLLOUT` với thời hạn hữu hạn.
- [main.cpp](../src/TCP_Client/main.cpp#L78) tách theo LF nên nhận cả dòng thiếu CR. Server kiểm tra CRLF chặt hơn. Có thể kiểm tra ký tự ngay trước LF trên client để hai phía nhất quán.

## Đối chiếu 17 chức năng

| Mục | Kết quả đối chiếu | Mã chính |
|---|---|---|
| 1. Truyền dòng | Server ghép dòng phân mảnh, tách nhiều dòng, giới hạn 8192 byte kể cả CRLF. Xem mục 3 và 5. | `linebuf.c`, `dispatch.c` |
| 2. I/O server | `poll`, non-blocking, xử lý gửi từng phần, buffer mặc định 256 KiB. | `loop.c` |
| 3. Log | Có thời điểm, kết quả, che mật khẩu, ghi ID trận, đội thắng và lý do. | `log.c`, `match.c` |
| 4. Quản lý tài khoản | Đăng ký không tự đăng nhập, đổi mật khẩu giữ phiên. Cần chốt lưu trữ ở mục 1–2. | `session.c`, `storage.c` |
| 5. Phiên | Có thay phiên, logout giữ TCP, tự kết nối lại và tiếp tục trận. Xem mục 5. | `session.c`, `main.cpp` |
| 6–7. Tạo và xóa đội | Ba slot, kiểm tra tên và quyền, báo thành viên khi xóa. | `team.c` |
| 8. Danh sách đội | Đúng trường dữ liệu, còn giới hạn ở mục 3. | `team.c` |
| 9–10. Xin vào, duyệt và xóa thành viên | Kiểm tra đội trưởng, đội đầy, yêu cầu trùng, cấm tự xóa, chọn lại đội trưởng theo slot. | `team.c`, `Lobby.qml` |
| 11–12. Thách đấu và bắt đầu | Kiểm tra quy mô, hướng gửi, chấp nhận, hủy, reset trận. Xem mục 4. | `team.c`, `match.c` |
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
| I/O | Lec06–07 có `poll`, `POLLIN/POLLOUT`, `fcntl`, `O_NONBLOCK`. Giữ cách tính timeout gần nhất bằng quét trận. Không cần thêm heap, heartbeat hoặc idle timeout 60 giây. Report dòng 145 và 591 cho phép giữ kết nối rảnh. |

### Nên bỏ hoặc thay trước

1. **`accept4` và cờ Linux.** Ở `loop.c:232,273`, có thể dùng `socket` và `accept` thường, sau đó dùng chung cách đặt non-blocking của Lec07 cho listener, socket vừa nhận và client. Đọc `F_GETFL` trước khi đặt `F_SETFL` với `flags | O_NONBLOCK`. `net.c:16` hiện đặt thẳng cờ. Nếu vẫn cần close-on-exec, xử lý riêng vì đây là cờ descriptor.
2. **Phần hỗ trợ ngoài đặc tả.** `pool.c:239–248` có retry, `nanosleep` và chế độ chỉ đọc. Có thể chỉ trả `9001` cho lần ghi lỗi, giữ trạng thái cũ và cho phép thử lại ở yêu cầu sau.

### Ngoại lệ có lý do để giữ

- **Qt Quick, QSocketNotifier, QTimer, QJsonDocument** — report chỉ định Qt 5.12. Qt quản lý GUI, thông báo socket sẵn sàng và JSON client. Các lời gọi socket Linux nằm trong `net.c`.
- **cJSON** — server cần đọc và tạo JSON lồng nhau, chuỗi escape và mảng. Tự tách chuỗi sẽ làm phần giao thức phức tạp hơn. Thư viện đã kèm mã và giấy phép.
- **OpenSSL libcrypto** — `auth.c` dùng `RAND_bytes`, `PKCS5_PBKDF2_HMAC`, `EVP_sha256`, `CRYPTO_memcmp`, `OPENSSL_cleanse` cho salt, băm, so sánh và xóa dữ liệu tạm. Report yêu cầu hash và salt. Không tự cài thuật toán. Kết nối TCP hiện không mã hóa mật khẩu khi truyền.
- **Thời gian và lưu file** — `clock_gettime` dùng đồng hồ đơn điệu cho 30/120 giây, thời gian thực cho deadline gửi client. `rename` được report yêu cầu. `mkstemp`, `fdopen`, `fflush`, `fsync` hỗ trợ ghi file tạm an toàn. `flock` chỉ cần nếu muốn ngăn hai server cùng ghi một file.
- **`eventfd`, `signalfd`, `pthread_sigmask`** — không thấy nêu tên trong lecture. Dùng để đánh thức `poll` khi có kết quả và xử lý dừng server tại luồng chính. Đây là lựa chọn Linux, không bắt buộc theo report. Giữ nếu ưu tiên ít mã và giải thích rõ ngoại lệ. Đổi sang pipe hoặc signal handler vẫn cần kỹ thuật ngoài ví dụ lecture và phải xử lý tình huống đánh thức bị bỏ lỡ.

Khi chuẩn bị nộp, nên cập nhật trạng thái trong `PLAN.md` và `PENDING.md`. Các ghi chú về rương, mã `9002` và tự ngắt kết nối rảnh sau 60 giây không còn phù hợp với report hiện tại.
