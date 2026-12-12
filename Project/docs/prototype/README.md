# Phi đội không gian · bản mẫu 13 chức năng

Đây là ảnh chụp từ client Qt chạy với server TCP cục bộ. Mỗi cửa sổ đại diện một phi công. Các quyết định khi rút gọn luật và giới hạn của bản mẫu nằm trong [ghi chú thiết kế](../PROTOTYPE.md).

## 1. Tài khoản

Tạo tài khoản rồi đăng nhập. Trong sảnh, phi công có thể đổi mật khẩu hoặc đăng xuất. Khi đăng nhập trên máy khác, phiên cũ đóng và máy mới tiếp tục trận đang chơi.

![Màn hình đăng nhập](login.png)

## 2. Lập đội

Người chưa có đội chọn **Tạo đội**, **Xin vào** hoặc mở **Lời mời**. Đội trưởng chọn **Mời bạn** để mời người đang rảnh và **Đơn xin** để duyệt yêu cầu. Mỗi đội giữ tối đa ba vị trí. Nút **Làm mới** tải lại danh sách đang xem.

![Đội hình và các đối thủ](lobby.png)

## 3. Thách đấu

Đội trưởng chọn đối thủ cùng số người. Đội nhận có thể đồng ý hoặc từ chối. Sau khi đối thủ đồng ý, đội gửi chọn **Bắt đầu**. Đổi thành viên sẽ hủy thách đấu.

![Thách đấu đã được chấp nhận](challenge.png)

## 4. Trong trận

Đội mình ở bên trái. Khi đến lượt, chọn **Tấn công** trên một tàu đối thủ. Server kiểm tra mục tiêu, trừ 100 HP và chuyển lượt. Mỗi lượt có 30 giây. Khi mất kết nối, client tự đăng nhập lại nếu còn thông tin phiên. Hai máy cần có đồng hồ đồng bộ để hiển thị đếm ngược chính xác.

![Chọn tàu để tấn công](battle.png)

## 5. Kết quả

Hạ hết tàu đối thủ hoặc chờ đối thủ mất kết nối liên tục 120 giây để thắng. Chọn **Về sảnh chờ** để tiếp tục với các đồng đội còn online.

![Thắng sau 19 lượt](result.png)

## Đối chiếu tiêu chí rút gọn

| Chức năng | Điểm | Cách kiểm tra |
| --- | ---: | --- |
| Truyền dòng | 1 | Bộ test tách một lệnh qua hai lần gửi, ghép nhiều lệnh và kiểm tra giới hạn 8192 byte. |
| I/O socket server | 2 | Chạy hai trận đồng thời. Một trận vẫn nhận lệnh trong khi trận kia chờ lượt. |
| Ghi log | 1 | Kiểm tra thời điểm, tên lệnh, kết quả và mật khẩu đã che trong log. |
| Đăng ký và quản lý tài khoản | 2 | Tạo tài khoản, đổi mật khẩu rồi thử đăng nhập bằng cả hai mật khẩu. |
| Đăng nhập và quản lý phiên | 2 | Mở phiên thứ hai và kiểm tra máy mới nhận đúng lượt. |
| Tạo đội | 1 | Tạo hai đội khác tên và thử tên trùng. |
| Liệt kê đội | 1 | Kiểm tra tên, đội trưởng, số người và trạng thái. |
| Xin vào và duyệt | 2 | Người thứ ba xin vào đội A. Đội trưởng từ chối rồi duyệt lần xin mới. |
| Mời và duyệt | 2 | Đội B mời người thứ tư, người đó chấp nhận. |
| Gửi và nhận thách đấu | 2 | Hai đội 2 người gửi và nhận, thử thách đấu trùng. |
| Bắt đầu | 1 | Đội gửi thử bắt đầu trước và sau khi đối thủ đồng ý. |
| Tấn công | 4 | Kiểm tra thứ tự A0, B0, A1, B1, A2, B2 trong trận 3v3. Thử bắn đồng đội hoặc sai lượt. |
| Kết quả | 1 | Kiểm tra bên thắng, số lượt, sát thương và HP khi tái đấu. |
| **Tổng theo đề xuất** | **22** | **13 chức năng** |

## Chạy thử trên Linux

Từ thư mục Project, dùng các gói biên dịch và Qt liệt kê trong [Dockerfile](../../Dockerfile). Cần Python 3 để chạy kiểm thử. Các bài kiểm thử tự tạo tài khoản trong thư mục tạm.

```sh
make server
make client
make test
python3 tests/test_game.py ./server --timers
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
