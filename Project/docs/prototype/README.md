# Phi đội không gian · bản mẫu 17 chức năng

Ảnh dưới đây là giao diện client Qt. Sảnh và màn hình trận được dựng lại bằng dữ liệu mẫu trong chế độ offscreen (không có Xvfb), nên số liệu trong ảnh là minh họa. Mỗi cửa sổ client đại diện một phi công. Các quyết định khi rút gọn luật và giới hạn của bản mẫu nằm trong [ghi chú thiết kế](../PROTOTYPE.md).

## 1. Tài khoản

Tạo tài khoản rồi đăng nhập. Trong sảnh, phi công có thể đổi mật khẩu hoặc đăng xuất. Khi đăng nhập trên máy khác, phiên cũ đóng và máy mới tiếp tục trận đang chơi.

![Màn hình đăng nhập](login.png)

## 2. Lập đội

Người chưa có đội chọn **Tạo đội** hoặc **Xin vào** một đội trong danh sách. Đội trưởng duyệt yêu cầu ở tab **Đơn xin**. Đội trưởng còn có nút **Xóa đội** và nút **Xóa** cạnh từng thành viên, cả hai đều hỏi xác nhận. Người bị xóa hoặc đội bị xóa thì quay về danh sách đội kèm thông báo. Mỗi đội giữ tối đa ba vị trí. Nút **Làm mới** tải lại danh sách đang xem.

![Đội hình và các đối thủ](lobby.png)

## 3. Thách đấu

Đội trưởng chọn đối thủ cùng số người. Đội nhận có thể đồng ý hoặc từ chối. Sau khi đối thủ đồng ý, đội gửi chọn **Bắt đầu**. Đổi thành viên sẽ hủy thách đấu.

![Thách đấu đã được chấp nhận](challenge.png)

## 4. Trong trận

Đội mình ở bên trái. Mỗi người bắt đầu với 1000 HP, pháo tự động 50 viên và 1000 coin, được cộng 300 coin mỗi khi đến lượt và 1000 coin khi hạ một tàu. Trong lượt, khung **Cửa hàng** cho mua đạn, laze, tên lửa, giáp và sửa tàu (không kết thúc lượt). **Nạp** dùng được cả ngoài lượt. Khung **Vũ khí khi tấn công** chọn pháo tự động hoặc các khẩu laze và số tên lửa; bấm **Tấn công** trên một tàu đối thủ để bắn và chuyển lượt. Mỗi lượt có 30 giây. Khi mất kết nối, client tự đăng nhập lại nếu còn thông tin phiên. Hai máy cần có đồng hồ đồng bộ để hiển thị đếm ngược chính xác.

![Chọn tàu để tấn công](battle.png)

## 5. Kết quả

Hạ hết tàu đối thủ để thắng. Tàu mất kết nối liên tục 120 giây thì bị loại. Chọn **Về sảnh chờ** để tiếp tục với các đồng đội còn online.

![Màn hình kết quả](result.png)

## Đối chiếu tiêu chí rút gọn

| Chức năng | Điểm | Cách kiểm tra |
| --- | ---: | --- |
| Truyền dòng | 1 | `test_session.py` và `test_linebuf`: một lệnh qua hai lần gửi, nhiều lệnh một lần gửi, giới hạn 8192 byte. |
| I/O socket server | 2 | `test_match.py`: hai trận chạy đồng thời, lệnh trận này không ảnh hưởng trận kia. `test_session.py`: 50 kết nối cùng lúc. |
| Ghi log | 1 | `test_session.py` và `test_match.py`: định dạng dòng log, mật khẩu đã che, dòng `MATCH_END`, mua đồ và hạ tàu. |
| Đăng ký và quản lý tài khoản | 2 | `test_session.py`: đăng ký, tên trùng, đổi mật khẩu, tài khoản bị khóa. |
| Đăng nhập và quản lý phiên | 2 | `test_session.py` và `test_match.py`: thay phiên, `FORCE_LOGOUT`, đăng nhập lại giữa trận nhận `MATCH_RESUME`. |
| Tạo đội | 1 | `test_team.py`: tên trùng, tên quá dài hoặc rỗng, đã có đội. |
| Xóa đội chơi | 1 | `test_team.py`: không phải đội trưởng, đội trong trận, `TEAM_DELETED`, hủy thách đấu và đơn xin. |
| Liệt kê đội | 1 | `test_team.py`: tên, đội trưởng, số người, `IDLE` rồi `IN_MATCH`. |
| Xin vào và duyệt | 2 | `test_team.py`: từ chối, đồng ý, xin trùng, đội đủ người, vòng đời đơn xin. |
| Xóa thành viên | 1 | `test_team.py`: `4002`, `5008`, `5006`, `KICKED`, giữ nguyên slot, hủy thách đấu. |
| Gửi và nhận thách đấu | 2 | `test_team.py`: gửi, từ chối, chấp nhận, hủy, thách đấu trùng, khác số người. |
| Bắt đầu cuộc chơi | 1 | `test_team.py`: bắt đầu trước và sau khi đối thủ đồng ý, `MATCH_START` cho cả hai đội. |
| Mua giáp | 2 | `test_ship.py`: lớp cơ bản và tăng cường, lớp ngoài bị trừ trước, thay lớp hư, `7005`. |
| Mua vũ khí | 4 | `test_ship.py`: thùng đạn, laze (tối đa 3), bộ nguồn, tên lửa (tối đa 4), `7004`, `7005`. |
| Sửa chữa tàu | 1 | `test_ship.py`: `7010`, hồi đúng phần thiếu, `7004`, `7002`. |
| Tấn công | 4 | `test_ship.py` và `test_match.py`: thứ tự A0 B0 A1 B1 A2 B2, pháo tự động, laze, tên lửa, giáp và HP, nạp đạn, các lỗi `7007`. |
| Xác định kết quả | 1 | `test_match.py`: bên thắng, số lượt, sát thương, tái đấu; `--timers` kiểm tra bỏ lượt và bỏ cuộc. |
| **Tổng** | **29** | **17 chức năng** |

## Chạy thử trên Linux

Từ thư mục Project, dùng các gói biên dịch và Qt liệt kê trong [Dockerfile](../../Dockerfile). Cần Python 3 để chạy kiểm thử. `make test` chạy `test_linebuf`, `test_session.py`, `test_team.py`, `test_ship.py` và `test_match.py`. Các bài kiểm thử tự tạo tài khoản trong thư mục tạm.

```sh
make server
make client
make test
python3 tests/test_match.py ./server --timers
```

Lệnh cuối mất khoảng hai phút. Để chơi thử, chạy server từ thư mục tạm riêng nhằm tránh thay đổi tài khoản và log trong repo.

```sh
project="$PWD"
demo="$(mktemp -d)"
mkdir -p "$demo/data" "$demo/logs"
(cd "$demo" && "$project/server" -c "$project/server.conf")
```

Mở hai cửa sổ từ thư mục Project. Dùng hai tài khoản khác nhau để thử 1v1. Chỉ dùng mật khẩu thử nghiệm vì TCP chưa mã hóa.

```sh
./build/client/client 127.0.0.1 5500 &
./build/client/client 127.0.0.1 5500 &
```
