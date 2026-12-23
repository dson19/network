#include "net.h"
#include "nonblocking.h"
#include <arpa/inet.h>
#include <errno.h>
#include <sys/socket.h>
#include <unistd.h>
// Mở socket TCP IPv4 non-blocking. fd trả về có thể vẫn đang kết nối.
int net_open(const char *address, unsigned short port)
{
    struct sockaddr_in peer = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, address, &peer.sin_addr) != 1)
        return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    if (set_nonblocking(fd) == 0 &&
        (connect(fd, (struct sockaddr *)&peer, sizeof peer) == 0 || errno == EINPROGRESS))  // EINPROGRESS là đang kết nối, phải chờ rồi kiểm tra SO_ERROR.
        return fd;  // Khi Qt báo ghi được, gọi net_ready để biết kết quả bắt tay TCP.
    close(fd);
    return -1;
}
// Kiểm tra SO_ERROR vì socket có thể báo ghi được cả khi connect thất bại.
int net_ready(int fd)
{
    int error = 0;
    socklen_t len = sizeof error;
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0;  // Cả việc đọc tùy chọn lẫn kết quả bắt tay đều phải thành công.
}
// Chuẩn hóa kết quả I/O cho Qt. Số dương là số byte, 0 là thử lại, -1 là EOF hoặc lỗi.
static int count(ssize_t n)
{
    if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
        return 0;
    return n > 0 ? (int)n : -1;
}
// Nhận một phần luồng TCP vào data. Session sẽ ghép các phần thành dòng JSON.
int net_read(int fd, char *data, size_t len) { return count(recv(fd, data, len, 0)); }
int net_write(int fd, const char *data, size_t len) { return count(send(fd, data, len, 0)); }  // Gửi tối đa len byte. Bên gọi giữ lại phần chưa gửi để thử tiếp khi socket ghi được.
void net_close(int fd) { close(fd); }  // Đóng descriptor sau khi ngừng theo dõi các sự kiện của socket.
