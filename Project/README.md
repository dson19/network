[Bản mẫu 13 chức năng, ảnh giao diện và hướng dẫn chạy thử](docs/prototype/README.md)

# Chạy project bằng Docker

Chạy các lệnh sau trong thư mục `Project` từ terminal Ubuntu trên WSL 2. Máy cần Docker và Docker Compose. Client có giao diện nên cần WSLg. Docker tự cài GCC, Qt 5 và các thư viện cần thiết trong image.

Chuẩn bị thư mục dữ liệu và log sau khi clone. Có thể bỏ `sudo` trong các lệnh Docker nếu tài khoản của bạn đã có quyền truy cập Docker daemon.

```bash
mkdir -p data logs
```

## Chạy server và client

```bash
sudo HOST_UID="$(id -u)" HOST_GID="$(id -g)" docker compose --profile gui up --build
```

Client mở cửa sổ trên Windows và kết nối đến server ở cổng TCP `5500`. Nếu server chạy trực tiếp trên máy đang chiếm cổng `5500`, dừng tiến trình đó trước khi chạy Compose.

## Chạy riêng server

```bash
sudo HOST_UID="$(id -u)" HOST_GID="$(id -g)" docker compose up --build -d server
```

Client chạy trực tiếp trên cùng máy có thể kết nối đến `127.0.0.1:5500`.

## Đăng nhập

Tạo tài khoản rồi đăng nhập để mở sảnh chờ. Nút **Đăng xuất** đưa bạn về màn hình đăng nhập.

## Danh sách dài

Với `TEAM_LIST`, `TEAM_JOIN_LIST` và `CHALLENGE_LIST`, client gửi lệnh như cũ để lấy trang đầu. Nếu `data` có `next_offset`, client gửi lại cùng lệnh với `offset` bằng giá trị đó. Trang cuối không có `next_offset`. Client Qt tự ghép các trang. Mỗi message vẫn tối đa 8192 byte kể cả CRLF.

`offset` là số phần tử cần bỏ qua trong danh sách hiện tại. Với thách đấu, server đếm chung cả hai hướng. Giá trị âm hoặc sai kiểu trả `2000`. Nếu danh sách thay đổi giữa hai lần đọc, dùng Refresh để lấy lại từ đầu.

## Dừng

```bash
sudo docker compose --profile gui down
```

## Chuyển dữ liệu sang máy khác

Server ghi trực tiếp vào `Project/data/` và `Project/logs/`. Các thư mục này vẫn ở trên máy khi xóa container. Để dùng lại tài khoản trên máy mới, dừng server trên máy cũ rồi sao chép `Project/data/` vào repo trên máy mới trước khi chạy. Repo đang theo dõi một số file trong hai thư mục này. Tránh đưa dữ liệu tài khoản và log thử nghiệm vào commit.

Nếu trước đây đã chạy bản Compose dùng volume `project_data`, dừng server rồi chạy lệnh sau từ `Project` để chép dữ liệu trong volume vào thư mục `data/` đang trống.

```bash
sudo docker volume inspect project_data >/dev/null &&
sudo docker run --rm \
  --mount type=volume,source=project_data,target=/old,readonly \
  --mount "type=bind,source=$PWD/data,target=/new" \
  -e "HOST_UID=$(id -u)" -e "HOST_GID=$(id -g)" debian:trixie-slim sh -eu -c '
    if [ -n "$(ls -A /new)" ]; then
      echo "Thư mục data/ phải trống." >&2
      exit 1
    fi
    cp -R /old/. /new/
    chown -R "$HOST_UID:$HOST_GID" /new
  '
```
