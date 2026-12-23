# Space Squadron — Hướng dẫn phần nền tảng mạng và tài khoản của Huy

Tài liệu này đi theo đường đi của một request để bạn hiểu kiến trúc, đọc được code, giải thích được lý do thiết kế và luyện trả lời khi bảo vệ. Phạm vi theo [bảng phân công](report/report.tex#L646) gồm server, giao thức chung, tầng socket client và giao diện tài khoản. Quản lý đội, thách đấu và trận đấu chỉ xuất hiện ở điểm giao tiếp với phiên hoặc vòng lặp mạng.

`request.c` kiểm tra JSON dùng chung cho toàn server. Khi ôn phần nền tảng, nhớ đọc cả file này. Các đoạn code trích dưới đây tập trung vào phần cần giải thích. Sơ đồ và mã giả lược bỏ một số nhánh lỗi.

## 0. Lộ trình học

| Chương | Nội dung | Lecture | Độ khó / 5 |
|---|---|---|---|
| [1](#c1) | Kiến trúc tổng thể | 05, 06 | 2 |
| [2](#c2) | Khởi tạo TCP server | 03, 04 | 2 |
| [3](#c3) | Non-blocking I/O và poll | 05, 06, 07 | 4 |
| [4](#c4) | Xử lý truyền dòng TCP | 04, 07 | 3 |
| [5](#c5) | Giao thức JSON và phân phối lệnh | 04 | 3 |
| [6](#c6) | Thread pool và đồng bộ luồng | 05 | 5 |
| [7](#c7) | Tài khoản và quản lý phiên | 01, 05 | 4 |
| [8](#c8) | Lưu trữ và bảo vệ mật khẩu | 01, 05 | 4 |
| [9](#c9) | Ghi log và xử lý ngắt kết nối | 04, 07 | 3 |
| [10](#c10) | TCP client và giao diện Qt | 03, 04, 07 | 3 |
| [11](#c11) | Theo dõi một lần LOGIN từ đầu đến cuối | Tổng hợp | — |
| [12](#c12) | Các trường hợp đã chạy thử | Thực hành | — |
| [13](#c13) | 22 câu hỏi bảo vệ | Ôn tập | — |
| [14](#c14) | Kế hoạch học trong 5 buổi | Ôn tập | — |

### Bài giảng nên mở song song

- [Lecture 01 — Review C Programming](../../lecture/Lec01.ReviewCProgramming.md)
- [Lecture 03 — Socket API Introduction](../../lecture/Lec03.SocketAPIIntroduction.md)
- [Lecture 04 — Elementary Sockets Programming](../../lecture/Lec04.ElementarySocketsProgramming.md)
- [Lecture 05 — Concurrent TCP Servers](../../lecture/Lec05.ConcurentServer.md)
- [Lecture 06 — I/O Multiplexing](../../lecture/Lec06.IOMultiplexing.md)
- [Lecture 07 — Advanced Socket I/O](../../lecture/Lec07.AdvancedIO.md)

**Ưu tiên Lecture 04–07.** Các bài này giải thích TCP stream, mô hình server đồng thời, multiplexing và non-blocking I/O. Các kỹ thuật `eventfd`, `signalfd`, snapshot và PBKDF2 là phần mở rộng trong project.

<a id="c1"></a>
## Chương 1. Kiến trúc tổng thể

### 1.1. Vì sao server tuần tự không phù hợp?

[Lecture 05](../../lecture/Lec05.ConcurentServer.md#L5) mở đầu bằng iterative TCP server. Mã giả của một server echo tuần tự như sau.

```c
while (1) {
    int client = accept(server, ...);
    while (1) {
        int n = recv(client, buffer, sizeof(buffer), 0);
        if (n <= 0) break;
        send(client, buffer, n, 0);
    }
    close(client);
}
```

Nếu A đã kết nối nhưng chưa gửi gì, server có thể nằm chờ trong `recv()` của A. B và C phải đợi đến khi server quay lại `accept()`. Trong game nhiều người chơi, một người đang suy nghĩ cũng có thể làm người khác phải chờ.

### 1.2. Các phương án phục vụ nhiều client

| Phương án | Cách hoạt động | Điểm cần cân nhắc |
|---|---|---|
| Iterative | Lần lượt xử lý từng client | Một client có thể giữ server rất lâu |
| `fork()` | Mỗi client một process | Khó chia sẻ trạng thái game |
| Một thread mỗi client | Tạo thread bằng `pthread_create()` | Số thread tăng theo số client, phải đồng bộ dữ liệu chung |
| `select()` | Một thread theo dõi nhiều tập fd | Descriptor phải nằm trong giới hạn `FD_SETSIZE` |
| `poll()` | Theo dõi mảng descriptor | Phải duyệt mảng mỗi vòng |
| `epoll()` | Linux quản lý tập descriptor đã đăng ký | Thêm thao tác đăng ký và quản lý sự kiện |

Project kết hợp **`poll()`, socket non-blocking, một nhóm worker và một writer chuyên ghi file**.

### 1.3. Ai làm việc gì?

```text
 Client A       Client B       Client C
     └─────────────┼─────────────┘
                   │ TCP
                   ▼
         ┌───────────────────────┐
         │ Main thread           │
         │ poll, accept, recv    │
         │ tách dòng, parse JSON │
         │ connection, session   │
         │ tạo phản hồi, send    │
         └───────────┬───────────┘
              ┌──────┴──────────┐
              ▼                 ▼
         read_queue         write_queue
           ┌──┴──┐               │
           ▼     ▼               ▼
        Worker  Worker         Writer ──► file tài khoản và log
           1      2              │
           └──────┴───────┬──────┘
                          ▼
                     result_queue
                          │ thông báo qua eventfd
                          ▼
                     Main thread
```

Theo [server.conf](../server.conf), ứng dụng mặc định có **4 luồng tính cả main**. Dù có 10 hay 100 client, số luồng này vẫn giữ nguyên.

| Luồng | Trách nhiệm |
|---|---|
| Main | Socket, connection, session, xử lý lệnh, cập nhật trạng thái |
| Worker 1 và 2 | Lấy dữ liệu xác thực trong RAM, băm và kiểm tra mật khẩu |
| Writer | Ghi tài khoản và log xuống file. Job ghi log không cần gửi kết quả về main |

**Chỉ main trực tiếp sửa trạng thái kết nối và phiên.** Worker nhận dữ liệu cần thiết qua Job rồi trả kết quả. Nhờ vậy các thao tác trên `Conn` và `User` không cần khóa riêng ở khắp nơi. Các hàng đợi dùng chung và dữ liệu xác thực vẫn cần đồng bộ.

### 1.4. Bản đồ mã nguồn

```text
Project/src/
├── common/
│   ├── protocol.h       Hằng số, giới hạn, mã lỗi
│   ├── protocol.c       Kiểm tra username, password, thông báo mặc định
│   ├── linebuf.h        Cấu trúc buffer nhận
│   ├── linebuf.c        Tách message TCP
│   ├── nonblocking.h    Thiết lập O_NONBLOCK
│   └── cJSON.*          Thư viện JSON bên ngoài
├── TCP_Server/
│   ├── main.c           Khởi động chương trình
│   ├── config.c         Đọc cấu hình
│   ├── conn.h           Cấu trúc connection
│   ├── loop.c           Event loop và socket
│   ├── request.c        Phân tích JSON
│   ├── dispatch.c       Phân phối lệnh, tạo response và event
│   ├── pool.c           Thread pool và writer
│   ├── session.c        Đăng ký, đăng nhập, quản lý phiên
│   ├── auth.c           Băm mật khẩu
│   ├── cache.c          Quản lý User trong RAM
│   ├── storage.c        Lưu trữ tài khoản
│   └── log.c            Ghi log
└── TCP_Client/
    ├── net.c            TCP socket phía client
    ├── main.cpp         Điều khiển kết nối và phiên Qt
    ├── Main.qml         Giao diện tài khoản
    ├── Field.qml        Ô nhập liệu
    └── Action.qml       Nút thao tác
```

Hãy theo một request qua từng lớp. Khi gặp lời gọi hàm chưa rõ, tìm hàm đó trong file tương ứng rồi quay lại luồng chính.

<a id="c2"></a>
## Chương 2. Khởi tạo TCP server

Đọc [Lecture 03](../../lecture/Lec03.SocketAPIIntroduction.md) và [Lecture 04](../../lecture/Lec04.ElementarySocketsProgramming.md).

### 2.1. Vòng đời TCP

```text
       SERVER                         CLIENT
       socket()                       socket()
          │                               │
        bind()                            │
          │                               │
       listen()                           │
          │                               │
       accept() ◄──────────────────── connect()
          │                               │
        recv()  ◄────────────────────── send()
          │                               │
        send()  ──────────────────────► recv()
          │                               │
        close()                        close()
```

Đây là trình tự logic. Project đưa các thao tác chờ kết nối và dữ liệu vào event loop.

### 2.2. Điểm bắt đầu

Mở [main.c](../src/TCP_Server/main.c). Hãy lần theo thứ tự sau.

```text
main()
  ├── Đọc tham số dòng lệnh
  ├── config_defaults() → config_load() → ghi đè port nếu có -p
  ├── log_set_timezone()
  ├── Tạo thư mục cha của file tài khoản và log nếu cần
  ├── storage_init() → atexit(storage_close)
  ├── cache_init() → session_load_users()
  ├── Thiết lập signal
  └── loop_run() → cache_free() khi thoát
```

Từ thư mục gốc repository, biên dịch và chạy như sau.

```bash
cd Project
make
./server
```

Có thể chạy `./server -p 6000` để đổi port hoặc `./server -c server.conf` để chỉ rõ file cấu hình. Trong [config.c](../src/TCP_Server/config.c), các giá trị mặc định được đặt trước khi đọc file.

```c
void config_defaults(Config *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    strcpy(cfg->bind_address, "0.0.0.0");
    cfg->port = 5500;
    cfg->send_buffer_max = 262144;
    cfg->read_workers = 2;
    cfg->job_queue_max = 10000;
    strcpy(cfg->accounts_path, "data/accounts.txt");
    strcpy(cfg->log_path, "logs/server.log");
    cfg->pbkdf2_iterations = 100000;
}
```

Thứ tự ưu tiên tăng dần là mặc định → file → `-p`. Hàm đọc file bỏ phần chú thích sau `#`, cắt khoảng trắng, tách khóa và giá trị ở `=` rồi kiểm tra miền giá trị. Khi không chỉ định `-c` và không mở được file mặc định, chương trình giữ cấu hình mặc định.

| Cấu hình | Giá trị | Ý nghĩa |
|---|---:|---|
| `bind_address` | `0.0.0.0` | Lắng nghe trên các interface IPv4 phù hợp |
| `port` | 5500 | Cổng TCP |
| `send_buffer_max` | 262144 | Tối đa 256 KiB chờ gửi mỗi kết nối |
| `read_workers` | 2 | Số worker xử lý xác thực |
| `job_queue_max` | 10000 | Giới hạn hàng đợi đọc và băm |
| `accounts_path` | `data/accounts.txt` | File tài khoản |
| `log_path` | `logs/server.log` | File log |
| `pbkdf2_iterations` | 100000 | Số vòng PBKDF2 mặc định |

### 2.3. Tạo listening socket

Đọc [open_listener()](../src/TCP_Server/loop.c#L276).

**Bước 1.** `socket(AF_INET, SOCK_STREAM, 0)` trả về một file descriptor (fd) khi thành công. `AF_INET` chọn IPv4, `SOCK_STREAM` chọn luồng byte, `0` chọn giao thức mặc định của tổ hợp này là TCP. Trên Linux, chương trình sử dụng số nguyên fd để tham chiếu tài nguyên. Thông thường 0, 1, 2 lần lượt là stdin, stdout, stderr. Các file và socket mở sau nhận fd còn trống.

**Bước 2.** `set_nonblocking(fd)` đặt socket lắng nghe ở chế độ non-blocking. Chương 3 giải thích vì sao.

**Bước 3.** Thiết lập `SO_REUSEADDR`.

```c
int one = 1;
setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
```

Tùy chọn này giúp giảm lỗi bind khi khởi động lại server trong một số tình huống còn kết nối TCP cũ ở `TIME_WAIT`. Nó không cho phép tùy ý chiếm cổng của server khác đang lắng nghe.

**Bước 4.** Khởi tạo địa chỉ.

```c
struct sockaddr_in addr = {0};
addr.sin_family = AF_INET;
addr.sin_port = htons((uint16_t)cfg->port);
inet_pton(AF_INET, cfg->bind_address, &addr.sin_addr);
```

Ba trường chính trong `sockaddr_in` là họ địa chỉ `sin_family`, port `sin_port` và địa chỉ `sin_addr`.

| Hàm | Chuyển đổi |
|---|---|
| `htons()` | Số 16 bit từ host sang network byte order |
| `ntohs()` | Số 16 bit từ network sang host |
| `htonl()` | Số 32 bit từ host sang network |
| `ntohl()` | Số 32 bit từ network sang host |
| `inet_pton()` | IP dạng chuỗi sang dạng nhị phân |
| `inet_ntop()` | IP nhị phân sang chuỗi |

Network byte order là big-endian. Máy x86 thường là little-endian. Port 5500 bằng `0x157C`, trong bộ nhớ little-endian có hai byte `7C 15`, trên mạng cần `15 7C`. `htons()` thực hiện chuyển đổi phù hợp.

**Bước 5.** `bind()` gắn socket với IP và port cục bộ. `listen()` chuyển socket sang trạng thái lắng nghe.

```c
bind(fd, (struct sockaddr *)&addr, sizeof addr);
listen(fd, SOMAXCONN);
```

Backlog liên quan tới các kết nối đang chờ `accept()`. Nó không xác định tổng số client đã kết nối mà server có thể phục vụ. `getsockname()` lấy địa chỉ thực tế sau khi bind, đặc biệt hữu ích nếu chọn port 0 để hệ điều hành tự cấp cổng.

### 2.4. Listening socket và connected socket

Trong [on_accept()](../src/TCP_Server/loop.c#L228), `accept(lfd, (struct sockaddr *)&addr, &alen)` trả về một fd mới cho từng client.

```text
            fd 5 tiếp tục lắng nghe
                     │
          ┌──────────┼──────────┐
          ▼          ▼          ▼
        fd 6       fd 7       fd 8
       Client A   Client B   Client C
```

Ba client đều có thể kết nối đến port 5500. Mỗi kết nối TCP được phân biệt bằng IP nguồn, port nguồn, IP đích và port đích. Server đặt từng fd mới ở chế độ non-blocking, cấp phát `Conn`, gán ID, chuyển IP và port thành chuỗi `peer`, lưu vào `g_conns[fd]` và ghi CONNECT.

Vòng `accept()` tiếp tục tới khi hết kết nối đang chờ. Khi cạn descriptor (`EMFILE` hoặc `ENFILE`), code thử nhả fd dự phòng mở từ `/dev/null` để nhận rồi đóng một kết nối và mở lại fd dự phòng.

<a id="c3"></a>
## Chương 3. Non-blocking I/O và poll()

Đây là phần quan trọng nhất về mạng. Mở [Lecture 06](../../lecture/Lec06.IOMultiplexing.md) và [Lecture 07](../../lecture/Lec07.AdvancedIO.md#L5).

### 3.1. Blocking và non-blocking

Giả sử gọi `recv(fd, buffer, 1024, 0)` khi chưa có dữ liệu.

```text
Blocking       gọi recv → chờ dữ liệu, EOF hoặc lỗi → trả về
Non-blocking   gọi recv → trả -1, errno = EAGAIN → làm việc khác
```

Project thiết lập cờ trong [nonblocking.h](../src/common/nonblocking.h).

```c
static inline int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}
```

`F_GETFL` lấy các cờ trạng thái hiện tại. Phép OR bit `flags | O_NONBLOCK` bổ sung cờ mới và giữ nguyên những cờ khác. `F_SETFL` áp dụng kết quả.

**Đã có poll() tại sao vẫn cần non-blocking?** Readiness cho biết một thao tác có thể tiến triển hoặc phát hiện điều kiện như EOF. Nó không đảm bảo đã nhận đủ message, gửi được hết dữ liệu hay lần đọc tiếp theo vẫn có byte. Trạng thái có thể thay đổi sau lúc kiểm tra. Non-blocking giúp event loop tránh mắc kẹt.

### 3.2. Đã có non-blocking tại sao cần poll()?

```c
while (1) {
    recv(client1, ...);
    recv(client2, ...);
    recv(client3, ...);
}
```

Cách trên liên tục tiêu tốn CPU ngay cả khi cả ba client im lặng. Đó là busy waiting. `poll()` cho phép luồng ngủ tới khi descriptor có sự kiện, hết thời gian chờ hoặc có lỗi hay ngắt.

### 3.3. Hợp đồng của poll()

```c
int poll(struct pollfd *fds, nfds_t nfds, int timeout);

struct pollfd {
    int fd;
    short events;
    short revents;
};
```

`fd` là descriptor cần theo dõi. Chương trình ghi yêu cầu vào `events`, kernel ghi kết quả vào `revents`. `nfds` là số phần tử trong mảng. Timeout tính theo mili giây, bằng 0 để kiểm tra ngay, âm để chờ vô hạn.

| Cờ | Ý nghĩa |
|---|---|
| `POLLIN` | Có thể đọc, nhận kết nối hoặc phát hiện EOF |
| `POLLOUT` | Có thể ghi một phần dữ liệu hoặc quá trình connect đã có kết quả |
| `POLLERR` | Có lỗi |
| `POLLHUP` | Hangup, có thể đồng thời còn dữ liệu đọc được |
| `POLLRDHUP` | Peer đã đóng chiều gửi trên stream socket |
| `POLLNVAL` | Descriptor không hợp lệ |

Giá trị trả về dương đếm số phần tử có sự kiện, 0 là hết timeout, -1 là lỗi hoặc bị ngắt. Với `EINTR`, vòng lặp của project chuẩn bị lại dữ liệu và chờ tiếp.

### 3.4. Mảng descriptor của project

Đọc [loop_run()](../src/TCP_Server/loop.c#L372).

```c
enum { POLL_LISTENER, POLL_WORKERS, POLL_SIGNALS, POLL_CLIENTS };
```

| Index | Descriptor | Chờ điều gì? |
|---:|---|---|
| 0 | `listener_fd` | Có client mới |
| 1 | `result_fd` | Worker hoặc writer có kết quả |
| 2 | `signal_fd` | SIGINT hoặc SIGTERM |
| 3 trở đi | Từng socket client | Đọc, ghi, đóng kết nối |

`poll(fds, count, match_timers())` nhận timeout dựa trên các mốc thời gian trong game. Điều cần nhớ ở đây là server có thể thức dậy vì hết thời gian chờ ngay cả khi mạng im lặng.

### 3.5. Một vòng xử lý diễn ra thế nào?

```text
while chưa nhận tín hiệu dừng
    Chuẩn bị các fd cố định và add_client_sockets()
    poll(fds, count, timeout)
    Kiểm tra signalfd, nếu cần dừng thì thoát
    Kiểm tra các mốc thời gian
    Xử lý sự kiện từng client
    Nhận kết quả từ worker và writer
    Accept kết nối mới
    free_dead()
```

Ví dụ A gửi LOGIN, B im lặng, C ngắt kết nối, worker vừa làm xong và D vừa kết nối.

| Descriptor | revents có thể gặp | Xử lý |
|---|---|---|
| Listener | POLLIN | Nhận D ở cuối vòng |
| Worker | POLLIN | Lấy các kết quả |
| Signal | 0 | Bỏ qua |
| A | POLLIN | Đọc byte và tách dòng |
| B | 0 | Không gọi recv |
| C | POLLIN hoặc cờ đóng | Phát hiện EOF hoặc lỗi |

Main xử lý A và C trước kết quả worker để phát hiện client đã ngắt. Sau đó nhận D để tránh tái sử dụng fd giữa lúc còn xử lý sự kiện cũ, cuối cùng giải phóng C.

Trong [add_client_sockets()](../src/TCP_Server/loop.c#L342), khi `busy` server theo dõi `POLLRDHUP` thay cho `POLLIN` để vẫn phát hiện đóng kết nối mà không đọc thêm request. Nếu có byte chờ gửi, thêm `POLLOUT`. Trong `handle_client_events()`, `POLLIN` được xử lý trước nhánh `POLLHUP` khi hai cờ này cùng xuất hiện.

### 3.6. Cấu trúc Conn

Mở [conn.h](../src/TCP_Server/conn.h).

```c
typedef struct Conn {
    int          fd;
    uint64_t     id;            /* tăng dần, không dùng lại (fd thì có thể bị cấp lại) */
    ConnState    state;
    char         peer[48];      /* ip:port */

    LineBuf      in;            /* buffer nhận */
    char        *out;           /* buffer gửi: out[out_off .. out_len) chưa gửi */
    size_t       out_len, out_off, out_cap;

    struct User *user;          /* phiên: tài khoản đang đăng nhập, NULL nếu chưa */
    int          busy;          /* đang chờ pool; request sau phải xếp hàng */

    char        *req_text;      /* request hiện tại (đã che mật khẩu) để ghi log */

    struct Conn *next_dead;
} Conn;
```

| Trường | Chức năng |
|---|---|
| `fd` | Socket của client |
| `id` | Mã định danh của lần kết nối |
| `state` | Trạng thái kết nối |
| `peer` | IP và port client |
| `in` | Dữ liệu đã nhận, chờ tách dòng |
| `out` | Vùng nhớ chứa dữ liệu gửi |
| `out_len` | Độ dài vùng dữ liệu hiện dùng |
| `out_off` | Số byte ở đầu đã gửi |
| `out_cap` | Dung lượng đã cấp phát |
| `user` | Tài khoản đang đăng nhập hoặc NULL |
| `busy` | Đang chờ tác vụ bất đồng bộ |
| `req_text` | Request đã che mật khẩu để ghi log |
| `next_dead` | Liên kết danh sách chờ giải phóng |

Ví dụ A có `fd = 7`, `id = 15`, `peer = "192.168.1.5:45678"`, `state = CS_LOGGED_IN`, `user` trỏ tới Huy và `busy = 0`. Server tra cứu bằng mảng `static Conn **g_conns`.

```text
g_conns[0..6] → NULL trong ví dụ này
g_conns[7]    → Conn A
g_conns[8]    → Conn B
g_conns[9]    → Conn C
```

Truy cập theo fd có độ phức tạp O(1). `ensure_slot()` mở rộng mảng khi fd mới vượt dung lượng. Chỉ số trong mảng `pollfd` và số fd là hai giá trị riêng.

### 3.7. Vì sao cần thêm connection ID?

1. A kết nối, nhận `fd = 7, id = 15`.
2. A gửi LOGIN, worker bắt đầu xác thực.
3. A ngắt kết nối, server đóng fd 7.
4. B kết nối, kernel cấp lại `fd = 7`, server gán `id = 16`.
5. Worker hoàn thành LOGIN của A và trả về cặp `(7, 15)`.

Nếu chỉ nhìn fd, kết quả của A có thể được áp dụng nhầm cho B. [conn_find()](../src/TCP_Server/loop.c#L46) kiểm tra cả hai giá trị.

```c
Conn *conn_find(int fd, uint64_t id)
{
    if (fd < 0 || (size_t)fd >= g_conns_cap)
        return NULL;
    Conn *c = g_conns[fd];
    return (c && c->id == id && c->state != CS_CLOSING) ? c : NULL;
}
```

Kết quả tra cứu là NULL vì `15 != 16`. Server bỏ kết quả LOGIN cũ. Đây cũng là lý do Job không giữ con trỏ `Conn *` để worker sử dụng về sau.

<a id="c4"></a>
## Chương 4. Xử lý truyền dòng TCP

Phần này tương ứng mục Xử lý truyền dòng, 1 điểm trong barem. Đọc [Lecture 04 — TCP echo and stream framing](../../lecture/Lec04.ElementarySocketsProgramming.md#L19).

### 4.1. TCP là luồng byte

**TCP bảo đảm thứ tự byte nhưng không giữ ranh giới giữa các lần send().** Ví dụ trong lecture, hai lần gửi `"bull"` và `"dog"` có thể được đọc một lần thành `"bulldog"` hoặc nhiều lần thành `"bu"`, `"lld"`, `"og"`.

```text
recv 1   {"cmd":"LOG
recv 2   IN","username":"huy","pass
recv 3   word":"123456"}\r\n
```

Nếu gọi `cJSON_Parse()` sau mỗi lần đọc, các đoạn riêng lẻ chưa tạo thành JSON hợp lệ. Hai đầu cần thống nhất cách xác định biên bản tin, gọi là framing.

### 4.2. Ba cách chia message

| Cách | Ví dụ | Cần lưu ý |
|---|---|---|
| Fixed-length | Mỗi message dài 1024 byte | Dễ đếm nhưng có thể lãng phí |
| Delimiter-based | Kết thúc bằng `\r\n` | Phải phân biệt dấu phân cách với dữ liệu |
| Length-prefixed | 4 byte đầu chứa chiều dài | Kiểm tra giới hạn và đọc đủ phần thân |

Project dùng JSON một dòng kết thúc bằng CRLF. `\r` là carriage return (0x0D), `\n` là line feed (0x0A). Trong ví dụ dưới, ký hiệu `\r\n` biểu diễn hai byte thật trên đường truyền.

```text
{"cmd":"LOGIN","username":"huy","password":"123456"}\r\n
{"cmd":"LOGOUT"}\r\n
```

### 4.3. Mỗi client có LineBuf riêng

Đọc [linebuf.h](../src/common/linebuf.h) và [protocol.h](../src/common/protocol.h).

```c
#define MAX_LINE_BYTES 65536
#define LINEBUF_CAP MAX_LINE_BYTES
typedef struct {
    char data[LINEBUF_CAP];
    size_t len;
} LineBuf;
```

Giới hạn 65.536 byte tính cả CRLF nên phần JSON tối đa 65.534 byte. A, B, C có buffer riêng để phần message còn thiếu của A không bị ghép với dữ liệu B.

### 4.4. Bốn hàm trong [linebuf.c](../src/common/linebuf.c)

```c
void linebuf_init(LineBuf *lb)
{
    lb->len = 0;
}

char *linebuf_space(LineBuf *lb, size_t *avail)
{
    *avail = LINEBUF_CAP - lb->len;
    return lb->data + lb->len;
}

void linebuf_commit(LineBuf *lb, size_t n)
{
    lb->len += n;
}

int linebuf_next(LineBuf *lb, char *out, size_t out_cap, size_t *out_len)
{
    char *nl = memchr(lb->data, '\n', lb->len);
    if (nl == NULL)
        return lb->len == LINEBUF_CAP ? -1 : 0;

    size_t consumed = (size_t)(nl - lb->data) + 1;
    int has_crlf = consumed >= 2 && lb->data[consumed - 2] == '\r';
    size_t n = consumed - (has_crlf ? 2 : 1);
    if (n >= out_cap)              /* không xảy ra khi out_cap >= LINEBUF_CAP */
        n = out_cap - 1;

    memcpy(out, lb->data, n);
    out[n] = '\0';
    *out_len = n;

    lb->len -= consumed;
    memmove(lb->data, lb->data + consumed, lb->len);
    return has_crlf ? 1 : -2;
}
```

- `linebuf_init()` đặt độ dài hiện tại về 0.
- `linebuf_space()` trả về `data + len` và số byte còn trống. Nếu có sẵn 10 byte, `recv()` ghi tiếp từ offset 10.
- `linebuf_commit()` cộng đúng số byte vừa nhận vào `len`.
- `linebuf_next()` tìm LF bằng `memchr()` trong số byte hợp lệ, xem ký tự trước đó có phải CR, sao chép phần nội dung ra ngoài, thêm NUL cho chuỗi C và dồn phần đuôi chưa xử lý về đầu.

`memcpy()` được dùng khi chép sang buffer khác. Khi dồn dữ liệu trong cùng một mảng, vùng nguồn và đích có thể chồng lấn nên phải dùng `memmove()`.

| Giá trị trả về | Ý nghĩa | Hành động |
|---:|---|---|
| 1 | Message đủ CRLF | Phân tích JSON |
| 0 | Chưa đủ một message | Chờ thêm byte |
| -1 | Đầy buffer mà chưa có LF | Thử trả 2000 rồi đóng kết nối |
| -2 | Có LF nhưng thiếu CR | Bỏ dòng lỗi, trả 2000, vẫn có thể đọc dòng sau |

### 4.5. Theo dõi buffer bằng tay

```text
Lần 1 nhận    {"cmd":"LOG
Buffer        [{"cmd":"LOG]                            → chưa đủ, trả 0

Lần 2 nhận    IN",...}\r\n{"cmd":"LOG
Buffer        [{"cmd":"LOGIN",...}\r\n][{"cmd":"LOG]  → lấy dòng đầu
Còn lại       [{"cmd":"LOG]

Lần 3 nhận    OUT"}\r\n
Buffer        [{"cmd":"LOGOUT"}\r\n]                  → lấy dòng thứ hai
Còn lại       []
```

Dấu `...` thay cho các trường hợp lệ của LOGIN. Đây là mô phỏng ở mức tách dòng. Nếu LOGIN đang đợi worker, server sẽ tạm hoãn xử lý phần sau đến khi `busy` trở về 0. Cách làm này xử lý được message bị chia nhỏ, nhiều message đến cùng lúc và một message đủ kèm phần đầu message sau.

### 4.6. on_readable() và recv()

Đọc [on_readable()](../src/TCP_Server/loop.c#L198).

```c
static void on_readable(Conn *c)
{
    while (c->state != CS_CLOSING && !c->busy) {
        size_t avail;
        char *p = linebuf_space(&c->in, &avail);
        if (avail == 0) {                  /* đầy mà process_lines không lấy ra được gì */
            message_too_long(c);
            return;
        }
        ssize_t n = recv(c->fd, p, avail, 0);
        if (n > 0) {
            linebuf_commit(&c->in, (size_t)n);
            process_lines(c);
            continue;
        }
        if (n == 0) {
            conn_close(c, "closed");
            return;
        }
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return;
        conn_close(c, errno == ECONNRESET ? "reset" : "recv_error");
        return;
    }
}
```

| Kết quả | Ý nghĩa |
|---|---|
| `n > 0` | Ghi nhận n byte, tách các dòng hoàn chỉnh và thử đọc tiếp nếu chưa busy |
| `n == 0` | Với yêu cầu đọc độ dài dương, peer đã kết thúc chiều gửi |
| `-1, EINTR` | Bị ngắt, thử lại |
| `-1, EAGAIN/EWOULDBLOCK` | Tạm hết dữ liệu, quay lại event loop |
| `-1, ECONNRESET` | Peer reset kết nối |

[process_lines()](../src/TCP_Server/loop.c#L173) lấy từng dòng khi connection chưa đóng và chưa busy. LF đơn dẫn tới `dispatch_line()` với độ dài 0, từ đó trả 2000. Nếu đầy mà không có LF, `message_too_long()` ghi mô tả lỗi, phản hồi và đóng socket.

### 4.7. Partial send và client nhận chậm

`send(fd, data, 1000, 0)` có thể chỉ nhận 400 byte vào bộ đệm kernel, lần sau 200 byte, sau đó gặp EAGAIN rồi mới gửi nốt 400 byte. Số byte được kernel nhận chưa chứng minh ứng dụng bên kia đã đọc.

```text
out_len = 1000, out_off = 400
[     400 byte đã gửi     ][      600 byte còn lại      ]
                           ↑
                       out + out_off
```

Đọc [flush_out()](../src/TCP_Server/loop.c#L72).

```c
static void flush_out(Conn *c)
{
    while (c->out_off < c->out_len) {
        ssize_t n = send(c->fd, c->out + c->out_off, c->out_len - c->out_off, MSG_NOSIGNAL);
        if (n > 0) {
            c->out_off += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        conn_close(c, errno == ECONNRESET || errno == EPIPE ? "reset" : "send_error");
        return;
    }
    if (c->out_off == c->out_len)
        c->out_off = c->out_len = 0;
}
```

[conn_send_line()](../src/TCP_Server/loop.c#L91) tính `pending = out_len - out_off`, dồn phần còn lại về đầu khi cần, mở rộng buffer, nối JSON và CRLF rồi thử gửi ngay. Nếu hết chỗ ở kernel, giữ nguyên phần chưa gửi.

```c
if (conn->out_off < conn->out_len) events |= POLLOUT;
```

Khi `POLLOUT` xuất hiện và connection còn mở, server gọi lại `flush_out()`. Gửi hết thì đặt hai chỉ số về 0.

**Vì sao không luôn đăng ký POLLOUT?** Socket thường writable khi send buffer còn trống. Đăng ký liên tục có thể làm `poll()` trả về ngay cả khi ứng dụng không có gì cần gửi, gây tốn CPU.

**Nếu client quá chậm thì sao?** Nếu `pending + n + 2 > send_buffer_max`, server đóng connection với lý do `send_buffer_full`. Mức mặc định 256 KiB giới hạn lượng dữ liệu chờ gửi cho từng client. Đây là cách xử lý áp lực dữ liệu (backpressure) trong project.

<a id="c5"></a>
## Chương 5. Giao thức ứng dụng và phân phối lệnh

### 5.1. Ba loại message

Client gửi request để yêu cầu thực hiện lệnh.

```json
{"cmd":"LOGIN","username":"Huy","password":"Demo123"}
```

Server trả response cho request đó.

```json
{"type":"res","code":1000,"msg":"OK","data":{"user_id":1,"username":"Huy","team_id":null}}
```

Server cũng có thể chủ động phát event, ví dụ khi có người đăng nhập cùng tài khoản từ máy khác.

```json
{"type":"evt","evt":"FORCE_LOGOUT","data":{"reason":"REPLACED"}}
```

Đây là cấu trúc quan sát được khi thử server. Mỗi JSON trên được nối thêm CRLF khi truyền.

### 5.2. Đường đi của request

```text
recv → LineBuf → process_lines → dispatch_line → request_parse
  → tra COMMANDS[] → kiểm tra quyền và tham số → handler
  → respond → conn_send_line → flush_out
```

Với request bất đồng bộ, handler có thể trả điều khiển về event loop trước khi `respond()` được gọi.

### 5.3. Phân tích JSON

[request.c](../src/TCP_Server/request.c) dùng cJSON để tạo cây dữ liệu C và bổ sung các quy tắc của giao thức.

| Hàm | Chức năng |
|---|---|
| `valid_utf8()` | Kiểm tra UTF-8 và loại byte NUL |
| `valid_tokens()` | Kiểm tra token, ký tự điều khiển, escape và dạng số |
| `number_end()` | Xác định điểm cuối và kiểm tra cú pháp số JSON |
| `duplicate_keys()` | Phát hiện khóa trùng, kể cả trong cấu trúc lồng |
| `request_parse()` | Yêu cầu một object hoàn chỉnh, không kèm dữ liệu thừa |
| `request_string()` | Lấy trường chuỗi theo đúng tên khóa |
| `request_int()` | Kiểm tra và lấy số nguyên biểu diễn được bằng int |

Ví dụ `{"cmd":"LOGIN","cmd":"LOGOUT"}` có thể khiến hai bộ phân tích chọn hai lệnh khác nhau. Project từ chối khóa trùng. Số thập phân hoặc số có số mũ có thể hợp lệ theo JSON nhưng sai dạng số nguyên của giao thức. Parser đánh dấu `integer_syntax` để dispatcher quyết định.

### 5.4. Dispatcher và con trỏ hàm

Đọc [dispatch.c](../src/TCP_Server/dispatch.c) và [Lecture 01](../../lecture/Lec01.ReviewCProgramming.md).

```c
typedef void (*Handler)(Conn *c, const cJSON *req);

/* need_login = 1: chưa đăng nhập thì trả 3001 trước khi xét tham số. */
typedef struct {
    const char *name;
    int         need_login;
    Handler     fn;
    const char *fields[3];   /* ngoài cmd, kể cả trường tùy chọn */
} Command;

static const Command COMMANDS[] = {
    { "REGISTER",          0, cmd_register, { "username", "password" } },
    { "LOGIN",             0, cmd_login, { "username", "password" } },
    { "CHANGE_PASSWORD",   1, cmd_change_password, { "old_password", "new_password" } },
    /* Các lệnh còn lại được lược bớt. */
};
```

Các dòng còn lại của bảng gồm những lệnh khác, trong đó có `{ "LOGOUT", 1, cmd_logout, { NULL } }`.

| Tên | need_login | Handler | Trường được phép ngoài cmd |
|---|---:|---|---|
| REGISTER | 0 | cmd_register | username, password |
| LOGIN | 0 | cmd_login | username, password |
| CHANGE_PASSWORD | 1 | cmd_change_password | old_password, new_password |
| LOGOUT | 1 | cmd_logout | Không có |

`Handler` là kiểu con trỏ hàm nhận một `Conn *` và một `const cJSON *`. Lệnh `command->fn(conn, request)` khi tra được LOGIN tương đương gọi `cmd_login(conn, request)`. Cách này tập trung quy tắc chọn hàm vào một bảng.

Sau khi parse, server che dữ liệu nhạy cảm cho log, tìm lệnh, kiểm tra trạng thái đăng nhập rồi mới kiểm tra các trường được phép. Vì thế một lệnh yêu cầu đăng nhập có thể trả 3001 trước khi xét tham số. Handler kiểm tra các trường bắt buộc và giá trị cụ thể. Sau khi handler trả về, dispatcher giải phóng cây JSON. Nếu cần dùng thông tin về sau, Job phải giữ bản sao.

### 5.5. Các mã kết quả cần nhớ

Xem [protocol.h](../src/common/protocol.h) và [protocol.c](../src/common/protocol.c).

| Code | Ý nghĩa | Ví dụ |
|---:|---|---|
| 1000 | OK | LOGIN đúng |
| 2000 | Syntax error | JSON sai, sai lệnh, thiếu trường bắt buộc hay có trường thừa |
| 3001 | Not logged in | LOGOUT khi chưa đăng nhập |
| 3002 | Already logged in | LOGIN hoặc REGISTER trên connection đã đăng nhập |
| 3003 | Invalid credentials | Sai mật khẩu, thông tin đăng ký không hợp lệ hoặc tên đã tồn tại |
| 9001 | Internal error | Hàng đợi xác thực đầy, lỗi ghi file |

### 5.6. respond() và send_event()

[respond()](../src/TCP_Server/dispatch.c#L99) lấy thông báo mặc định nếu cần, tạo JSON, đính kèm data khi thành công, chuyển sang chuỗi một dòng, gửi, ghi log rồi giải phóng bộ nhớ.

```c
void respond(Conn *c, int code, const char *msg, cJSON *data)
{
    if (!msg)
        msg = proto_default_msg(code);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "res");
    cJSON_AddNumberToObject(o, "code", code);
    cJSON_AddStringToObject(o, "msg", msg);
    if (data && code == RC_OK)
        cJSON_AddItemToObject(o, "data", data);
    else
        cJSON_Delete(data);

    char *s = cJSON_PrintUnformatted(o);
    if (s && strlen(s) <= MAX_LINE_BYTES - 2) {
        conn_send_line(c, s);
    } else {
        code = RC_INTERNAL_ERROR;
        msg = proto_default_msg(code);
        conn_send_line(c, "{\"type\":\"res\",\"code\":9001,\"msg\":\"Internal error\"}");
    }
    log_request(c, code, msg);
    free(s);
    cJSON_Delete(o);
    free(c->req_text);
    c->req_text = NULL;
}
```

Nếu không tạo được chuỗi hoặc response vượt giới hạn, server thử trả 9001. `send_event()` dùng `type = "evt"`, tên sự kiện và dữ liệu. Event có thể đến giữa lúc client đang chờ response. Nếu event quá dài, server ghi log `EVENT_NOT_SENT`.

<a id="c6"></a>
## Chương 6. Thread pool và đồng bộ luồng

Đọc [Lecture 05 — Threads](../../lecture/Lec05.ConcurentServer.md#L23). Phần khó nhất là hiểu luồng nào được phép sửa dữ liệu nào, khi nào cần mutex và cách báo kết quả về main.

### 6.1. Vì sao đã có poll() vẫn cần worker?

Để xác thực LOGIN, server phải chạy PBKDF2 với 100.000 vòng theo cấu hình. Nếu main tự băm, trong thời gian đó B và C không được xử lý, D chưa được accept. Non-blocking socket không làm giảm thời gian tính toán.

```text
Main thread                         Worker
Nhận LOGIN A
   ├──── gửi Job ──────────────────► Băm mật khẩu A
   ├──── xử lý B                          │
   ├──── xử lý C                          │
   ├──── accept D                         │
   ◄──── thông báo có kết quả ────────────┘
Trả lời A
```

### 6.2. Thread pool là gì?

Khi server khởi động, `pool_start()` tạo sẵn các worker bằng `pthread_create()` cùng một writer. Worker tồn tại lâu dài và lấy việc từ queue. Cách này giảm chi phí tạo, hủy thread theo request và giới hạn số công việc CPU chạy đồng thời. Số worker có thể điều chỉnh trong cấu hình.

### 6.3. Job chứa gì?

Đọc [pool.h](../src/TCP_Server/pool.h).

```c
typedef enum {
    /* chạy trên thread pool */
    JOB_VERIFY_LOGIN,     /* Kiểm tra mật khẩu đăng nhập */
    JOB_CHANGE_PASSWORD,
    JOB_HASH_NEW,         /* Băm mật khẩu đăng ký */
    /* chạy trên luồng ghi file */
    JOB_W_INSERT_USER,    /* Ghi danh sách có tài khoản mới */
    JOB_W_PASSWORD,
    JOB_W_LOG             /* Ghi log, không trả kết quả */
} JobType;

enum { JOB_STATUS_OK = 0, JOB_STATUS_ERROR = -1 };

typedef struct Job {
    JobType  type;
    int      fd;              /* kết nối đã gửi request */
    uint64_t conn_id;         /* để nhận ra fd đã bị cấp lại cho kết nối khác */

    int64_t  user_id;
    char     username[USERNAME_MAX + 1];
    char     pw[PASSWORD_MAX + 1];
    char     new_pw[PASSWORD_MAX + 1];
    uint8_t  previous[HASH_LEN];
    int      iterations;
    uint8_t  salt[SALT_LEN];
    uint8_t  hash[HASH_LEN];
    char    *text;            /* dòng log, đã có '\n' */

    int      status;          /* JOB_STATUS_* */
    int      ok;              /* kết quả so sánh mật khẩu */
    struct Account *snapshot;    /* bản chờ ghi, chuyển cho storage khi ghi thành công */

    struct Job *next;
} Job;
```

Ví dụ LOGIN của A có `type = JOB_VERIFY_LOGIN`, `fd = 7`, `conn_id = 15`, `user_id = 1`, `username = "Huy"`, mật khẩu nhận được và số vòng băm. `status` cho biết công việc có thực thi thành công không. `ok` cho biết mật khẩu có khớp không. Worker có thể chạy thành công nhưng kết luận mật khẩu sai.

| Loại Job | Luồng | Công việc |
|---|---|---|
| JOB_VERIFY_LOGIN | Worker | Kiểm tra mật khẩu |
| JOB_HASH_NEW | Worker | Băm mật khẩu đăng ký |
| JOB_CHANGE_PASSWORD | Worker | Kiểm tra mật khẩu cũ, băm mật khẩu mới |
| JOB_W_INSERT_USER | Writer | Ghi danh sách có tài khoản mới |
| JOB_W_PASSWORD | Writer | Ghi thay đổi mật khẩu |
| JOB_W_LOG | Writer | Ghi log, tự giải phóng Job |

**Vì sao không truyền trực tiếp Conn * cho worker?** Connection có thể bị đóng và giải phóng trước khi tác vụ chạy xong. Dùng con trỏ cũ có thể gây use-after-free. Job giữ `fd` và `conn_id` để main tra cứu lại khi nhận kết quả.

### 6.4. Các hàng đợi

Trong [pool.c](../src/TCP_Server/pool.c), có ba hàng đợi được chia sẻ giữa các luồng.

```text
Main           → read_queue   → Workers
Main           → write_queue  → Writer
Workers/Writer → result_queue → Main
```

```c
typedef struct {
    Job *head;
    Job *tail;
    int len;
} JobQueue;
```

```text
head                        tail
  ↓                           ↓
Job A ──────► Job B ──────► Job C
```

`job_queue_push()` thêm cuối và `job_queue_pop()` lấy đầu theo FIFO. Hai worker có thể hoàn thành khác thứ tự lấy việc. `read_queue` có giới hạn mặc định 10.000 Job đang chờ. Nếu đầy, `pool_submit_read()` trả lỗi và handler phản hồi 9001. Giới hạn này không áp dụng cho mọi queue.

Ngoài ra, `pending_changes` ở `session.c` chỉ do main quản lý để tuần tự hóa các thay đổi tài khoản trước khi chuyển sang writer.

### 6.5. Mutex giải quyết vấn đề gì?

Các thread chia sẻ bộ nhớ. Thao tác `queue->len++` có thể gồm đọc, cộng và ghi. Hãy xét hai thread cùng cập nhật mà không khóa.

```text
Ban đầu len = 5
A đọc 5      B đọc 5
A tính 6     B tính 6
A ghi 6      B ghi 6
```

Đây là minh họa một cập nhật bị mất. Trong C, truy cập xung đột không được đồng bộ còn dẫn tới hành vi không xác định. Project dùng `read_mu`, `write_mu` và `result_mu` cho từng queue. Bên gọi các hàm push/pop phải giữ khóa khi queue được chia sẻ.

```c
int pool_submit_read(Job *job)
{
    pthread_mutex_lock(&read_mu);
    if (read_queue.len >= read_q_max) {
        pthread_mutex_unlock(&read_mu);
        return -1;
    }
    job_queue_push(&read_queue, job);
    pthread_cond_signal(&read_cv);
    pthread_mutex_unlock(&read_mu);
    return 0;
}
```

### 6.6. Condition variable giúp worker chờ việc

Nếu worker cứ chạy vòng lặp kiểm tra queue rỗng, CPU bị lãng phí. Trong [worker_main()](../src/TCP_Server/pool.c#L127), worker chờ trên `read_cv`.

```c
static void *worker_main(void *arg)
{
    (void)arg;

    for (;;) {
        pthread_mutex_lock(&read_mu);
        while (!read_queue.head && !read_stopping)
            pthread_cond_wait(&read_cv, &read_mu);
        if (read_stopping) {
            pthread_mutex_unlock(&read_mu);
            break;
        }
        Job *job = job_queue_pop(&read_queue);
        pthread_mutex_unlock(&read_mu);

        switch (job->type) {
        case JOB_VERIFY_LOGIN:
            verify_password(job);
            break;
        case JOB_CHANGE_PASSWORD:
            verify_password(job);
            if (job->ok) hash_password(job, job->new_pw);
            break;
        case JOB_HASH_NEW:
            hash_password(job, job->pw);
            break;
        default:
            job->status = JOB_STATUS_ERROR;
            break;
        }
        push_result(job);
    }
    return NULL;
}
```

1. Worker khóa `read_mu` rồi kiểm tra queue.
2. Nếu chưa có việc và chưa dừng, `pthread_cond_wait()` nhả mutex và đưa worker vào trạng thái chờ theo cơ chế phối hợp.
3. Main lấy mutex, thêm Job, gọi `pthread_cond_signal()` và nhả mutex.
4. Worker thức dậy, lấy lại mutex, kiểm tra điều kiện rồi lấy Job.
5. Worker nhả mutex trước khi băm để main và worker khác vẫn truy cập được queue.

**Vì sao dùng while thay cho if?** Worker có thể thức dậy dù chưa có việc (spurious wakeup), một worker khác có thể đã lấy mất Job, hoặc server đang dừng. Điều kiện cần được kiểm tra lại dưới mutex.

### 6.7. Worker đánh thức main bằng eventfd

Nếu worker chỉ thêm kết quả vào queue, main có thể vẫn đang ngủ trong `poll(fds, count, -1)`. Project tạo `eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)`. Đây là bộ đếm trong kernel được truy cập qua descriptor.

```c
static void push_result(Job *job)
{
    wipe_passwords(job);  /* Luồng chính chỉ cần kết quả xác thực. */
    pthread_mutex_lock(&result_mu);
    job_queue_push(&result_queue, job);
    pthread_mutex_unlock(&result_mu);
    uint64_t one = 1;
    while (write(result_fd, &one, sizeof one) < 0 && errno == EINTR)
        ;
}
```

```text
Worker hoàn thành
   → đưa Job vào result_queue dưới mutex
   → write(result_fd, 1)
   → poll của main thức dậy
   → on_pool_results()
   → pool_take_results()
   → session_on_result() cho từng Job
```

**eventfd chỉ thông báo có kết quả. Dữ liệu thực tế nằm trong result_queue.** [on_pool_results()](../src/TCP_Server/loop.c#L315) đọc bộ đếm, lấy cả danh sách kết quả rồi xử lý từng Job. Nhiều kết quả có thể được xử lý trong một lần thức dậy. `push_result()` xóa vùng mật khẩu trong Job trước khi chuyển lại main.

### 6.8. Vì sao cần busy?

Giả sử client gửi liền hai dòng JSON, LOGIN rồi LOGOUT. Nếu xử lý ngay cả hai, LOGIN vừa được giao cho worker thì LOGOUT có thể thấy chưa đăng nhập và trả 3001 trước khi LOGIN trả 1000.

Trong [process_lines() và conn_set_busy()](../src/TCP_Server/loop.c#L173), main tạm dừng riêng connection đang chờ.

```c
static void process_lines(Conn *c)
{
    char line[LINEBUF_CAP + 1];            /* không dùng static: hàm có thể được gọi lồng */
    while (c->state != CS_CLOSING && !c->busy) {
        size_t len;
        int r = linebuf_next(&c->in, line, sizeof line, &len);
        if (r == 0)
            return;
        if (r == -1) {
            message_too_long(c);
            return;
        }
        dispatch_line(c, line, r == -2 ? 0 : len);
    }
}

void conn_set_busy(Conn *c, int busy)
{
    if (c->state == CS_CLOSING)
        return;
    c->busy = busy;
    if (!busy)
        process_lines(c);
}
```

```text
A gửi LOGIN + LOGOUT
  → main giao LOGIN cho worker, busy = 1
  → LOGOUT đã nhận nằm lại trong LineBuf
  → main phục vụ client khác
  → nhận kết quả LOGIN, trả 1000, gắn phiên
  → conn_set_busy(conn, 0) gọi lại process_lines()
  → xử lý LOGOUT, trả 1000
```

Việc gọi lại `process_lines()` rất quan trọng vì LOGOUT có thể đã nằm trong bộ nhớ ứng dụng. Khi đó kernel không nhất thiết phát thêm POLLIN. Thử nghiệm ở chương 12 xác nhận hai phản hồi 1000 theo đúng thứ tự.

<a id="c7"></a>
## Chương 7. Tài khoản và quản lý phiên

### 7.1. Phân biệt Account, User và Conn

| Cấu trúc | Vai trò | Định nghĩa |
|---|---|---|
| Account | Thông tin tài khoản, salt, hash, số vòng băm | [storage.c](../src/TCP_Server/storage.c) |
| User | Trạng thái người dùng trong RAM | [cache.h](../src/TCP_Server/cache.h) |
| Conn | Một kết nối TCP | [conn.h](../src/TCP_Server/conn.h) |

Khi Huy chưa mở game, server đã có Account và User. `user->conn = NULL` nghĩa là offline. Sau khi kết nối, `Conn` có fd, trạng thái `CS_CONNECTED` và `user = NULL`. Đăng nhập thành công mới tạo liên kết hai chiều.

```text
Conn A                                 User Huy
┌─────────────────┐                   ┌───────────────────┐
│ fd = 7          │                   │ id = 1            │
│ user ───────────┼──────────────────►│ username = "Huy"  │
│                 │◄──────────────────┼──── conn          │
└─────────────────┘                   └───────────────────┘
```

Trong [attach()](../src/TCP_Server/session.c#L42), main gắn phiên bằng hai con trỏ.

```c
static void attach(Conn *conn, User *user)
{
    conn->user = user;
    user->conn = conn;
    conn->state = CS_LOGGED_IN;
}
```

Mỗi request kế tiếp đi trên TCP connection này đã có danh tính qua `conn->user`. Giao thức không yêu cầu JWT hoặc session token cho từng request.

### 7.2. Trạng thái và busy

```text
accept()
   ↓
CS_CONNECTED ◄──── đăng nhập thất bại ──────┐
   │ LOGIN                                  │
   ▼                                        │
CS_AUTH_PENDING ────────────────────────────┘
   │ thành công
   ▼
CS_LOGGED_IN ───── LOGOUT ─────► CS_CONNECTED

Mọi trạng thái đang mở ── lỗi hoặc ngắt kết nối ──► CS_CLOSING
```

`state` mô tả trạng thái nghiệp vụ. `busy` cho biết có đang chờ tác vụ khiến request tiếp theo phải đợi hay không.

| Đang làm gì? | state | busy |
|---|---|---:|
| Chờ đăng ký hoàn thành | CS_CONNECTED | 1 |
| Chờ kiểm tra đăng nhập | CS_AUTH_PENDING | 1 |
| Chờ đổi mật khẩu | CS_LOGGED_IN | 1 |
| Đã đăng nhập và sẵn sàng | CS_LOGGED_IN | 0 |

### 7.3. Cache người dùng

[cache.c](../src/TCP_Server/cache.c) dùng bảng băm 4096 bucket, xử lý va chạm bằng danh sách nối.

```text
table[0]    → NULL
table[1]    → User A → User B
table[2]    → User C
table[158]  → Huy (ví dụ minh họa)
table[4095] → NULL
```

```c
/* Bảng băm nối chuỗi: username (chữ thường) -> User. */
#define BUCKETS 4096

static User *table[BUCKETS];

static unsigned hash_name(const char *s)
{
    unsigned h = 5381;                    /* djb2 */
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        h = h * 33 + c;
    }
    return h % BUCKETS;
}
```

Hàm băm là biến thể djb2. Code chuyển chữ hoa ASCII thành chữ thường trước khi băm và dùng `strcasecmp()` để so sánh trong bucket. Vì vậy `Huy`, `huy` và `HUY` cùng tìm thấy một User. Tra cứu trung bình gần O(1) khi phân bố tốt và tải phù hợp, xấu nhất O(n). Hàm băm này chọn vị trí tra cứu. PBKDF2 ở chương 8 phục vụ xác thực mật khẩu.

### 7.4. REGISTER

Mở [cmd_register()](../src/TCP_Server/session.c#L97).

```json
{"cmd":"REGISTER","username":"Huy","password":"Demo123"}
```

**Bước 1–2. Lấy và kiểm tra thông tin.**

```c
void cmd_register(Conn *conn, const cJSON *request)
{
    const char *name = request_string(request, "username");
    const char *pw = request_string(request, "password");
    if (!name || !pw) {
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }
    if (!proto_valid_username(name) || !proto_valid_password(pw) || cache_find(name)) {
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }

    /* Giữ chỗ tên trong RAM để 2 người không đăng ký trùng cùng lúc. */
    User *user = cache_add(0, name, 0);
    Job *job = job_for(conn, JOB_HASH_NEW);
    if (!user || !job) {
        if (user)
            cache_remove(user);
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    user->pending = 1;
    copy_str(job->username, sizeof job->username, name);
    copy_str(job->pw, sizeof job->pw, pw);
    if (pool_submit_read(job) != 0) {
        cache_remove(user);
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn_set_busy(conn, 1);
}
```

Nếu thiếu trường hoặc trường sai kiểu, trả 2000. Theo [protocol.c](../src/common/protocol.c), username dài 3–20 ký tự, chỉ gồm chữ cái ASCII, chữ số và `_`. Password dài 6–64 ký tự ASCII từ 0x21 đến 0x7E, không có khoảng trắng. Sai quy tắc hoặc tên đã có trả 3003.

**Bước 3. Giữ chỗ.** Main gọi `cache_add(0, name, 0)` rồi đặt `user->pending = 1`. ID 0 thể hiện tài khoản chưa có ID chính thức.

```text
Nếu chưa giữ chỗ                   Với pending
A kiểm tra → chưa có               A kiểm tra → chưa có
A chuyển sang băm                  A thêm User pending vào cache
B kiểm tra → chưa có               B kiểm tra → đã có Huy
B cũng bắt đầu băm                 B nhận 3003
```

Do main quản lý cache, kiểm tra và giữ chỗ diễn ra tuần tự. Nếu không tạo được Job hoặc hàng đợi đầy, server dọn chỗ đã giữ và phản hồi lỗi.

**Bước 4–5. Băm mật khẩu.** Main tạo `JOB_HASH_NEW`, sao chép dữ liệu, gọi `pool_submit_read()` và đặt `busy = 1`. Worker gọi `hash_password(job, job->pw)` để sinh salt và tính hash.

**Bước 6–7. Lưu tài khoản.** Khi nhận kết quả, main đổi loại Job sang `JOB_W_INSERT_USER`. Nếu băm thành công, Job đi vào quy trình sau.

```text
queue_change → save_next → storage_prepare → pool_submit_write
   → writer gọi storage_save → main nhận kết quả → storage_commit
```

**Bước 8. Hoàn tất.** Nếu thành công, `finish_change()` đặt `user->id = job->user_id` và `user->pending = 0`. Nếu ghi lỗi, main xóa User giữ chỗ. Nếu connection còn tồn tại, main phản hồi và bỏ busy.

**Đăng ký không tự đăng nhập.** Chạy thử REGISTER → 1000, rồi LOGOUT ngay → 3001. Server đã lưu tài khoản nhưng chưa gọi `attach()`.

### 7.5. LOGIN

Mở [cmd_login()](../src/TCP_Server/session.c#L132).

```text
Client                   Main                         Worker
   │──── LOGIN ──────────►│                              │
   │                      ├── cache_find()               │
   │                      ├── JOB_VERIFY_LOGIN ─────────►│
   │                      ├── CS_AUTH_PENDING, busy = 1  ├── Lấy salt/hash
   │                      │                              ├── PBKDF2, so sánh
   │                      │◄────── eventfd ──────────────┤
   │                      ├── finish_login()             │
   │◄──── 1000 OK ────────┤                              │
   │                      ├── attach()                   │
   │                      └── busy = 0                   │
```

**Bước 1–3.** Main kiểm tra username và password, tra cache, tạo Job và chuyển sang trạng thái chờ.

```c
void cmd_login(Conn *conn, const cJSON *request)
{
    const char *name = request_string(request, "username");
    const char *pw = request_string(request, "password");
    if (!name || !pw) {
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }

    if (!proto_valid_password(pw)) {
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }
    Job *job = job_for(conn, JOB_VERIFY_LOGIN);
    if (!job) {
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    /* Tên sai định dạng hoặc không tồn tại: vẫn cho pool băm thử (user_id = 0)
     * rồi trả 3003, để thời gian trả lời không lộ tên nào có tồn tại. */
    User *user = proto_valid_username(name) ? cache_find(name) : NULL;
    job->user_id = (user && !user->pending) ? user->id : 0;
    copy_str(job->username, sizeof job->username, user ? user->username : "");
    copy_str(job->pw, sizeof job->pw, pw);
    if (pool_submit_read(job) != 0) {
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn->state = CS_AUTH_PENDING;
    conn_set_busy(conn, 1);
}
```

Nếu tên không hợp lệ, không tồn tại hoặc đang pending, `user_id` bằng 0. Với password hợp lệ về định dạng, worker vẫn băm thử để giảm chênh lệch thời gian trả lời giữa tên tồn tại và tên không tồn tại.

**Bước 4.** [verify_password()](../src/TCP_Server/pool.c#L95) lấy salt, hash và số vòng từ RAM, tính lại hash từ mật khẩu nhập, so sánh và lưu bản hash đã dùng khi xác thực đúng.

```c
static void verify_password(Job *job)
{
    uint8_t salt[SALT_LEN] = {0}, stored[HASH_LEN] = {0}, computed[HASH_LEN];
    int iterations = job->iterations;
    int found = 0;

    if (job->user_id > 0) {
        int status = storage_user_get_credentials(job->user_id, salt, stored, &iterations);
        if (status == STORAGE_ERROR) {
            job->status = JOB_STATUS_ERROR;
            return;
        }
        found = status == STORAGE_OK;
    }
    /* Vẫn băm khi tài khoản không tồn tại để thời gian trả lời như nhau. */
    if (auth_hash(job->pw, salt, iterations, computed) != 0) {
        job->status = JOB_STATUS_ERROR;
        return;
    }
    job->ok = found && auth_equal(computed, stored);
    if (job->ok) memcpy(job->previous, stored, HASH_LEN);
    job->status = JOB_STATUS_OK;
}
```

**Bước 5.** Main dùng `conn_find(fd, conn_id)` để tìm đúng kết nối. Trong [finish_login()](../src/TCP_Server/session.c#L202), main kiểm tra lại tài khoản.

```c
static void finish_login(Conn *conn, Job *job)
{
    conn->state = CS_CONNECTED;
    if (job->status != JOB_STATUS_OK) {
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    User *user = job->ok ? cache_find(job->username) : NULL;
    if (!user || user->pending || user->id != job->user_id || user->locked ||
        !storage_hash_matches(user->id, job->previous)) {
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }

    Conn *old = user->conn;
    /* Log LOGIN dùng danh tính trước request. Chỉ thay phiên nếu gửi được. */
    respond(conn, RC_OK, NULL, team_identity(user));
    if (conn->state == CS_CLOSING)
        return;
    attach(conn, user);
    team_online(user, old != NULL);
    if (old) {
        session_force_logout(old, "REPLACED");
        conn_close(old, "replaced");
    }
}
```

Vì sao kiểm tra hai lần? Hãy theo bốn mốc.

1. A gửi LOGIN với mật khẩu cũ.
2. Worker đọc hash cũ.
3. B đổi mật khẩu và server commit hash mới.
4. Worker kết luận mật khẩu của A khớp với bản cũ.

`storage_hash_matches(user->id, job->previous)` phát hiện hash hiện tại đã khác. Kết quả cũ bị từ chối. Main còn kiểm tra User tồn tại, không pending, đúng ID và không bị khóa.

**Bước 6.** Main lưu con trỏ phiên cũ, gọi `respond()`, kiểm tra connection mới có chuyển sang closing hay không rồi mới `attach()`. Sau đó cập nhật trạng thái online, xử lý phiên cũ và bỏ busy. Việc gọi `respond()` chưa bảo đảm client đã đọc phản hồi.

### 7.6. Hai máy đăng nhập cùng tài khoản

```text
Ban đầu       Conn A ◄────► User Huy       Conn B chưa đăng nhập
Sau LOGIN B   Conn A         User Huy ◄────► Conn B
                ↓
           FORCE_LOGOUT
                ↓
              close
```

Máy A nhận event sau trong lần chạy thử rồi nhận EOF.

```json
{"type":"evt","evt":"FORCE_LOGOUT","data":{"reason":"REPLACED"}}
```

Chi tiết đáng chú ý nằm trong [detach()](../src/TCP_Server/session.c#L50).

```c
static void detach(Conn *conn)
{
    if (conn->user) {
        if (conn->user->conn == conn) {
            conn->user->conn = NULL;
            team_offline(conn->user);
        }
        conn->user = NULL;
    }
    if (conn->state == CS_LOGGED_IN)
        conn->state = CS_CONNECTED;
}
```

Khi gỡ A, `user->conn` đã trỏ tới B. Nếu gán NULL vô điều kiện sẽ xóa cả phiên B. Điều kiện `conn->user->conn == conn` chỉ cho phép chính phiên hiện tại xóa liên kết từ User và đánh dấu offline.

### 7.7. CHANGE_PASSWORD

Đọc [cmd_change_password()](../src/TCP_Server/session.c#L165).

```json
{"cmd":"CHANGE_PASSWORD","old_password":"Demo123","new_password":"Demo456"}
```

```text
Kiểm tra đã đăng nhập → kiểm tra định dạng cả hai mật khẩu
  → JOB_CHANGE_PASSWORD → worker xác thực mật khẩu cũ
  → nếu đúng, sinh salt và băm mật khẩu mới
  → main kiểm tra kết quả và kết nối
  → chuẩn bị bản mới, đối chiếu hash cũ
  → writer ghi file → main commit → 1000 OK
```

```c
case JOB_CHANGE_PASSWORD:
    verify_password(job);
    if (job->ok) hash_password(job, job->new_pw);
    break;
```

Mật khẩu cũ phải đúng trước khi tạo hash mới. Nếu connection đã mất khi kết quả xác thực đổi mật khẩu trở về, `session_on_result()` bỏ Job ở bước này.

### 7.8. LOGOUT và disconnect

Trong [cmd_logout()](../src/TCP_Server/session.c#L193), server gọi `respond(conn, RC_OK, NULL, NULL)` trước rồi `detach(conn)` để ghi log khi còn biết tên người dùng.

| Hành vi | LOGOUT | Disconnect |
|---|---|---|
| Đóng socket | Không | Có |
| Gỡ phiên | Có | Có |
| LOGIN lại trên socket cũ | Có | Không |
| User còn trong cache | Có | Có |
| Conn | Về CS_CONNECTED | CS_CLOSING rồi giải phóng |

Sau LOGOUT thông thường, `conn->user` và `user->conn` trở về NULL. Khi disconnect, `free_dead()` gọi `session_on_close()` để gỡ phiên trước khi giải phóng Conn.

<a id="c8"></a>
## Chương 8. Lưu trữ tài khoản và mật khẩu

Phần này mở rộng kiến thức C và đồng bộ luồng trong bài giảng.

### 8.1. Server lưu mật khẩu như thế nào?

Đọc [auth.h](../src/TCP_Server/auth.h) và [auth.c](../src/TCP_Server/auth.c).

```c
int auth_hash(const char *password, const uint8_t salt[SALT_LEN], int iterations,
              uint8_t out[HASH_LEN])
{
    int ok = PKCS5_PBKDF2_HMAC(password, (int)strlen(password), salt, SALT_LEN,
                               iterations, EVP_sha256(), HASH_LEN, out);
    return ok == 1 ? 0 : -1;
}

int auth_new_salt(uint8_t salt[SALT_LEN])
{
    return RAND_bytes(salt, SALT_LEN) == 1 ? 0 : -1;
}

int auth_equal(const uint8_t a[HASH_LEN], const uint8_t b[HASH_LEN])
{
    return CRYPTO_memcmp(a, b, HASH_LEN) == 0;
}

void auth_wipe(void *p, unsigned long n)
{
    OPENSSL_cleanse(p, n);
}
```

Project dùng PBKDF2-HMAC-SHA256 với salt 16 byte, đầu ra 32 byte và 100.000 vòng theo cấu hình hiện tại.

```text
Đăng ký
Mật khẩu + salt ngẫu nhiên + số vòng → PBKDF2 → lưu hash và salt

Đăng nhập
Mật khẩu nhập + salt đã lưu + số vòng tương ứng → PBKDF2
                                                     ↓
                                            So sánh với hash đã lưu
```

- `RAND_bytes()` sinh salt riêng. Hai người dùng cùng mật khẩu vẫn có thể có hash khác nhau.
- `PKCS5_PBKDF2_HMAC()` tính kết quả từ mật khẩu và các tham số.
- `CRYPTO_memcmp()` so sánh hai vùng hash có độ dài cố định.
- `OPENSSL_cleanse()` xóa vùng bộ nhớ chứa mật khẩu trong Job sau khi xử lý.

**Hạn chế khi bảo vệ.** Server lưu hash, nhưng trường `password` vẫn đi trong JSON qua TCP chưa có TLS. Băm phía server bảo vệ dữ liệu lưu trữ. Hướng cải thiện cho đường truyền là sử dụng TLS.

### 8.2. Các file dữ liệu

[storage.c](../src/TCP_Server/storage.c) lưu mỗi dòng theo thứ tự `id|username|hash|salt`, không có header.

```text
1|Huy|<64 ký tự hex>|<32 ký tự hex>
2|Son|<64 ký tự hex>|<32 ký tự hex>
```

Mỗi byte cần hai chữ số hex nên 32 byte hash thành 64 ký tự và 16 byte salt thành 32 ký tự.

| File | Chức năng |
|---|---|
| `data/accounts.txt` | ID, tên, hash, salt |
| `data/accounts.txt.lock` | Khóa ngăn các server cùng sử dụng kho tài khoản |
| `data/accounts.txt.meta` | Số vòng khác mặc định hoặc cờ khóa tài khoản khi cần |

Metadata gắn với cả ID và salt. Khi nạp, server chỉ áp dụng bản ghi có salt khớp, tránh dùng metadata của lần đổi mật khẩu khác. File chính chưa có thì server tạo snapshot rỗng.

### 8.3. LOGIN có đọc lại file mỗi lần không?

```text
Khởi động
accounts.txt → storage_init() → danh sách Account trong RAM
                  → session_load_users() → bảng băm User trong RAM

Đăng nhập
cache_find(username) → lấy user_id → storage_user_get_credentials()
                  → sao chép salt, hash, số vòng từ Account trong RAM
```

Worker lấy thông tin xác thực dưới mutex, sau đó nhả khóa rồi băm. Mỗi lần LOGIN không cần đọc lại file. Tra tên qua cache và tìm Account theo ID là hai bước khác nhau. Hàm `by_id()` hiện duyệt danh sách nối.

### 8.4. Vì sao cần cả Account và User?

[Account](../src/TCP_Server/storage.c) phục vụ xác thực và lưu trữ.

```c
struct Account {
    int64_t id;
    char name[USERNAME_MAX + 1];
    uint8_t salt[SALT_LEN], hash[HASH_LEN];
    int iterations, locked;
    struct Account *next;
};
```

[User](../src/TCP_Server/cache.h) phục vụ trạng thái hoạt động và tra cứu theo tên.

```c
typedef struct User {
    int64_t       id;                     /* 0 khi đang chờ cấp (REGISTER) */
    char          username[USERNAME_MAX + 1];
    int           locked;
    int           pending;                /* 1: tên đang được giữ chỗ cho REGISTER */
    struct Conn  *conn;                   /* phiên hiện tại, NULL = offline */
    struct Team  *team;
    struct User  *next;                   /* nối chuỗi trong bảng băm */
} User;
```

Khi server khởi động lại, tài khoản vẫn tồn tại trên đĩa. Các con trỏ connection của phiên cũ không được lưu. Người chơi cần đăng nhập lại để lập phiên mới.

### 8.5. Snapshot giúp tránh ghi dở file chính

Giả sử file có Huy, Sơn và An. Muốn thêm Bình, nếu mở file chính bằng `"w"` rồi ghi lại, server có thể gặp lỗi sau khi mới ghi Huy và Sơn. Lúc đó dữ liệu An cũng mất.

```text
Danh sách Account hiện tại
           ↓
storage_prepare() tạo bản sao chứa thay đổi
           ↓
Writer gọi storage_save()
           ↓
Ghi metadata nếu cần và ghi file tạm
           ↓
fflush → fsync → fclose → rename
           ↓
Main nhận thành công → storage_commit()
```

Đọc [snapshot()](../src/TCP_Server/storage.c#L148).

```c
static int snapshot(const Account *head)
{
    char tmp[PATH_MAX + 16];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", filename);
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "w");
    int ok = f != NULL;
    for (const Account *a = head; ok && a; a = a->next) {
        char h[HASH_LEN*2+1], s[SALT_LEN*2+1];
        hex(h, a->hash, HASH_LEN);
        hex(s, a->salt, SALT_LEN);
        ok = fprintf(f, "%" PRId64 "|%s|%s|%s\n", a->id, a->name, h, s) > 0;
    }
    if (f) {
        if (fflush(f) || fsync(fd)) ok = 0;
        if (fclose(f)) ok = 0;
    } else close(fd);
    if (ok && rename(tmp, filename) == 0) return 0;
    unlink(tmp);
    return -1;
}
```

- `mkstemp()` tạo file tạm riêng.
- `fflush()` đẩy dữ liệu từ buffer của thư viện C xuống hệ điều hành.
- `fsync()` yêu cầu đồng bộ file xuống thiết bị lưu trữ.
- `rename()` thay thế tên file chính một cách nguyên tử khi cùng filesystem. Nếu thất bại, code dọn file tạm.
- `storage_commit()` thay danh sách Account trong RAM dưới mutex rồi giải phóng bản cũ.

Trong quá trình chuẩn bị và ghi, LOGIN vẫn có thể dùng bản hiện tại. Cách làm này giảm nguy cơ file chính bị ghi dở. Code chưa `fsync()` thư mục chứa file sau khi đổi tên nên không thể khẳng định chịu được mọi tình huống mất điện.

### 8.6. Vì sao có một writer mà còn cần pending_changes?

A đăng ký Huy, B đăng ký Sơn. Nếu hai snapshot đều được chuẩn bị từ danh sách rỗng, bản A chỉ chứa Huy và bản B chỉ chứa Sơn. Dù writer ghi A trước B, bản B vẫn có thể làm mất Huy.

[save_next()](../src/TCP_Server/session.c#L259) tuần tự hóa cả bước **chuẩn bị** thay đổi.

```c
static void save_next(void)
{
    if (saving) return;
    Job *job;
    while ((job = job_queue_pop(&pending_changes)) != NULL) {
        int rc = storage_prepare(&job->snapshot, &job->user_id, job->username, job->previous,
                                 job->hash, job->salt, job->iterations);
        if (rc != STORAGE_OK) {
            finish_change(job, rc == STORAGE_CONSTRAINT ? RC_INVALID_CREDENTIALS : RC_INTERNAL_ERROR);
            continue;
        }
        saving = 1;
        pool_submit_write(job);
        return;
    }
}

static void queue_change(Job *job)
{
    job_queue_push(&pending_changes, job);
    save_next();
}
```

```text
A → prepare → save → commit
                         ↓
B                 → prepare → save → commit
```

`saving` ngăn tạo snapshot thứ hai khi snapshot đầu đang ghi. Khi main nhận kết quả, nó commit nếu thành công, hoàn tất Job rồi gọi `save_next()` cho việc kế tiếp. B được chuẩn bị từ trạng thái mới nhất đã commit. Với đổi mật khẩu, `storage_prepare()` còn đối chiếu hash trước đó.

**Đánh đổi.** Chuẩn bị bản sao và ghi lại toàn bộ danh sách có chi phí tăng theo số tài khoản. Việc sao chép diễn ra ở main nên cũng có thể kéo dài một vòng xử lý. Cấu trúc này dễ theo dõi cho đồ án nhỏ nhưng cần xem xét lại khi số tài khoản tăng lớn.

### 8.7. Mutex và khóa file

| | `pthread_mutex_lock(&mutex)` | `flock()` |
|---|---|---|
| Phạm vi | Các thread trong cùng server | Các process cùng tuân thủ khóa file |
| Bảo vệ | Dữ liệu xác thực trong RAM | Quyền sử dụng kho tài khoản |
| Ví dụ | Worker sao chép thông tin khi main thay danh sách | Hai server cùng khởi động với cùng đường dẫn |

Trong `flock(lock_fd, LOCK_EX | LOCK_NB)`, `LOCK_EX` yêu cầu khóa độc quyền. `LOCK_NB` giúp báo lỗi ngay nếu không lấy được khóa. Server giữ fd của file khóa tới khi `storage_close()` chạy.

<a id="c9"></a>
## Chương 9. Ghi log, đóng kết nối và shutdown

### 9.1. Ba loại log

Đọc [log.c](../src/TCP_Server/log.c).

| Hàm | Ghi nhận |
|---|---|
| `log_request()` | Request và mã phản hồi |
| `log_conn()` | CONNECT, DISCONNECT cùng lý do |
| `log_server()` | START, SHUTDOWN, thông tin hệ thống |

Ví dụ từ lần chạy thử với tài khoản giả.

```text
[21/12/2026 22:12:44]$127.0.0.1:51676$CONNECT
[21/12/2026 22:12:44]$127.0.0.1:51676$-${"cmd": "LOGIN", "username": "huy", "password": "***"}$1000 OK
[21/12/2026 22:12:44]$127.0.0.1:51676$Huy${"cmd": "LOGOUT"}$1000 OK
```

Định dạng log request là `[Thời gian]$IP:Port$Username$Request$Code Message`. Server đặt múi giờ `Asia/Ho_Chi_Minh` và xử lý các ký tự điều khiển, dấu `$` trong trường để bảo vệ cấu trúc dòng.

**Vì sao LOGIN thành công mà username là dấu gạch ngang?** `respond()` ghi log trước `attach()` nên lúc đó chưa có User gắn với connection. LOGOUT gọi `respond()` trước `detach()` nên vẫn ghi được Huy.

### 9.2. Che mật khẩu

`log_mask_request()` chuyển dữ liệu như sau.

```text
Trước   {"cmd":"LOGIN","username":"Huy","password":"Demo123"}
Sau     {"cmd":"LOGIN","username":"Huy","password":"***"}
```

Các khóa chứa `password` như `old_password` và `new_password` cùng hai khóa `pass_hash`, `salt` được che. Với JSON lỗi, dispatcher lưu `(invalid JSON)` để tránh ghi nội dung thô có thể chứa mật khẩu.

```text
Main tạo nội dung → JOB_W_LOG → write_queue → writer → server.log
```

Writer ghi nối tiếp, xử lý ghi thiếu byte và EINTR. Sau đó tự giải phóng Job ghi log, không cần đánh thức main để báo kết quả riêng.

### 9.3. Đóng connection

Đọc [conn_close()](../src/TCP_Server/loop.c#L126).

```c
void conn_close(Conn *c, const char *reason)
{
    if (c->state == CS_CLOSING)
        return;
    c->state = CS_CLOSING;

    /* Đóng "êm": gửi FIN sau phần đã gửi, rồi đọc bỏ dữ liệu client gửi dở.
     * Nếu close() khi còn dữ liệu chưa đọc, kernel gửi RST và client có thể
     * mất luôn message cuối (ví dụ lỗi dòng quá dài, FORCE_LOGOUT). */
    shutdown(c->fd, SHUT_WR);
    char junk[4096];
    for (int i = 0; i < 16 && recv(c->fd, junk, sizeof junk, MSG_DONTWAIT) > 0; i++)
        ;
    close(c->fd);
    g_conns[c->fd] = NULL;

    char what[64];
    snprintf(what, sizeof what, "DISCONNECT %s", reason);
    log_conn(c, what);

    c->next_dead = g_dead;
    g_dead = c;
}
```

Kiểm tra `CS_CLOSING` tránh đóng lặp. Theo [Lecture 04](../../lecture/Lec04.ElementarySocketsProgramming.md#L11), cần phân biệt các thao tác sau.

| Lệnh | Tác dụng |
|---|---|
| `shutdown(fd, SHUT_RD)` | Dừng nhận |
| `shutdown(fd, SHUT_WR)` | Dừng gửi, vẫn có thể đọc |
| `shutdown(fd, SHUT_RDWR)` | Dừng cả hai chiều |
| `close(fd)` | Nhả descriptor của process |

Project thử đọc bỏ dữ liệu còn tồn đọng sau `SHUT_WR`, tối đa 16 lần, mỗi lần 4096 byte. Mục đích là giảm nguy cơ TCP reset làm mất thông báo cuối. Cách này không bảo đảm mọi byte còn trong buffer ứng dụng đã đến client. Sau khi đóng, server xóa ô `g_conns[fd]` và ghi DISCONNECT.

### 9.4. Vì sao không free(c) ngay?

Nếu `conn_send_line()` gặp lỗi giữa lúc xử lý sự kiện, code bên ngoài hàm đó có thể vẫn cần đọc `c->state`. Giải phóng ngay sẽ gây nguy cơ use-after-free. Vì vậy server thêm Conn vào danh sách `g_dead`. Cuối vòng, [free_dead()](../src/TCP_Server/loop.c#L150) mới tháo phiên và giải phóng bộ nhớ.

```c
static void free_dead(void)
{
    while (g_dead) {
        Conn *c = g_dead;
        g_dead = c->next_dead;
        session_on_close(c); /* Không đổi đội hình giữa lúc đang gửi event. */
        free(c->out);
        free(c->req_text);
        free(c);
    }
}
```

Việc gỡ phiên muộn cũng tránh thay đổi trạng thái liên quan ngay giữa lúc server phát sự kiện.

### 9.5. SIGPIPE

Gửi tới socket đã bị đóng có thể phát SIGPIPE, với hành vi mặc định có thể kết thúc process. Server đặt `signal(SIGPIPE, SIG_IGN)` và dùng `MSG_NOSIGNAL` trong `send()`. Nhờ vậy server có thể kiểm tra lỗi gửi và xử lý từng kết nối. Client cũng bỏ qua SIGPIPE.

### 9.6. Ctrl+C và quá trình dừng server

[main.c](../src/TCP_Server/main.c) chặn SIGINT và SIGTERM trước khi tạo worker để các luồng mới kế thừa mặt nạ signal.

```c
sigemptyset(&set);
sigaddset(&set, SIGINT);
sigaddset(&set, SIGTERM);
pthread_sigmask(SIG_BLOCK, &set, NULL);
```

[loop_run()](../src/TCP_Server/loop.c#L372) tạo `signalfd(-1, &set, SFD_NONBLOCK | SFD_CLOEXEC)` để xử lý tín hiệu qua cùng cơ chế chờ descriptor.

```text
Ctrl+C → SIGINT → signalfd → poll thức dậy → thoát vòng lặp
  → đóng listener
  → thông báo FORCE_LOGOUT với lý do SHUTDOWN cho phiên đang hoạt động
  → đóng client, free_dead()
  → xử lý tiếp thay đổi đã vào quy trình ghi
  → dừng worker và writer, pthread_join()
  → giải phóng tài nguyên và nhả khóa file
```

`pool_stop()` đặt cờ dừng và dùng `pthread_cond_broadcast()` để đánh thức các luồng đang ngủ. Writer ghi hết hàng đợi trước khi thoát. Các công việc đọc còn chờ có thể bị bỏ qua, nên không hứa mọi request đã nhận đều được hoàn thành khi dừng.

<a id="c10"></a>
## Chương 10. TCP client và giao diện Qt

### 10.1. Kiến trúc client

```text
Main.qml    Giao diện đăng ký, đăng nhập, đổi mật khẩu
   ↓
main.cpp    Class Session, JSON, trạng thái, QTimer, QSocketNotifier
   ↓
net.c       socket, connect, send, recv, close
   ↓
TCP Server
```

Trong [main.cpp](../src/TCP_Client/main.cpp), chương trình đưa đối tượng C++ `Session` vào QML với tên `session` bằng `setContextProperty()` rồi nạp `Main.qml`. Địa chỉ mặc định là `127.0.0.1:5500`. `app.exec()` chạy vòng lặp sự kiện Qt.

### 10.2. Non-blocking connect

Đọc [net.c](../src/TCP_Client/net.c) cùng [Lecture 07](../../lecture/Lec07.AdvancedIO.md#L17).

```c
int net_open(const char *address, unsigned short port)
{
    struct sockaddr_in peer = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, address, &peer.sin_addr) != 1)
        return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    if (set_nonblocking(fd) == 0 &&
        (connect(fd, (struct sockaddr *)&peer, sizeof peer) == 0 || errno == EINPROGRESS))
        return fd;
    close(fd);
    return -1;
}

int net_ready(int fd)
{
    int error = 0;
    socklen_t len = sizeof error;
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0;
}

static int count(ssize_t n)
{
    if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
        return 0;
    return n > 0 ? (int)n : -1;
}

int net_read(int fd, char *data, size_t len) { return count(recv(fd, data, len, 0)); }
int net_write(int fd, const char *data, size_t len) { return count(send(fd, data, len, 0)); }
void net_close(int fd) { close(fd); }
```

Client dùng IPv4, đổi port bằng `htons()`, đổi chuỗi địa chỉ bằng `inet_pton()`, tạo socket TCP và đặt non-blocking.

| Kết quả connect | Ý nghĩa |
|---|---|
| 0 | Kết nối thành công ngay |
| -1 và EINPROGRESS | Đang kết nối, chờ sự kiện |
| Lỗi khác | Đóng fd và báo thất bại |

Khi socket writable, kết nối có thể đã thành công hoặc đã thất bại. `net_ready()` dùng `getsockopt(..., SO_ERROR, ...)` để phân biệt. Chỉ tiếp tục gửi nếu lấy được kết quả và error bằng 0.

Chú ý hàm bọc `count()` của client đổi EINTR, EAGAIN và EWOULDBLOCK thành 0, còn EOF hoặc lỗi khác thành -1. Vì vậy cách đọc kết quả `net_read()` khác cách đọc `recv()` gốc.

### 10.3. Vì sao client không tự gọi poll()?

Qt đã có event loop xử lý chuột, bàn phím, giao diện và timer. [sendRequest()](../src/TCP_Client/main.cpp#L149) gắn socket vào vòng lặp này qua `QSocketNotifier`.

```cpp
    void sendRequest(QString cmd, QJsonObject fields = {}) {
        if (busy()) return;
        if (fd < 0) {
            fd = net_open(address.toLatin1().constData(), port);
            if (fd < 0) return reset("Cannot connect to the server.");
            reader = new QSocketNotifier(fd, QSocketNotifier::Read, this);
            writer = new QSocketNotifier(fd, QSocketNotifier::Write, this);
            connect(reader, &QSocketNotifier::activated, this, [this] { receive(); });
            connect(writer, &QSocketNotifier::activated, this, [this] {
                if (!net_ready(fd)) return reset("Cannot connect to the server.");
                int n = net_write(fd, outgoing.constData(), outgoing.size());
                if (n < 0) return reset("Could not send the request.");
                outgoing.remove(0, n);
                writer->setEnabled(!outgoing.isEmpty());
            });
        }
        fields["cmd"] = cmd;
        pending = cmd;
        outgoing = QJsonDocument(fields).toJson(QJsonDocument::Compact) + "\r\n";
        writer->setEnabled(true);
        deadline.start(15000);
        emit changed();
    }
```

Khi reader phát `activated`, Qt gọi `receive()`. Khi writer phát `activated`, callback kiểm tra kết nối rồi gửi dữ liệu.

| Server | Client |
|---|---|
| `poll()` | `QSocketNotifier` |
| `POLLIN` | `QSocketNotifier::Read` |
| `POLLOUT` | `QSocketNotifier::Write` |
| `LineBuf` | `QByteArray incoming` |
| `Conn.out` | `QByteArray outgoing` |
| Event loop tự viết | Event loop của Qt |

### 10.4. Người dùng nhấn Sign in

Trong [Main.qml](../src/TCP_Client/Main.qml#L39), `submit()` yêu cầu bộ gõ hoàn tất văn bản đang nhập, chặn gửi lặp khi busy và kiểm tra xác nhận mật khẩu khi đăng ký.

```qml
    function submit() {
        Qt.inputMethod.commit()
        if (session.busy) return
        if (signup && password.text !== confirmation.text) {
            notify("Passwords do not match.", "error")
            return
        }
        session.authenticate(signup, username.text, password.text)
    }
```

`Q_INVOKABLE` cho phép QML gọi hàm C++ [authenticate()](../src/TCP_Client/main.cpp#L189).

```cpp
    Q_INVOKABLE void authenticate(bool signup, QString username, QString password) {
        if (!proto_valid_username(username.toUtf8().constData()) || username.contains(QChar::Null))
            return emit notice("Username needs 3–20 Latin letters, digits or underscores.");
        if (!validPassword(password))
            return emit notice("Use 6–64 printable ASCII characters without spaces.");
        if (busy()) return;
        forgetLogin();
        if (!signup) {
            loginName = username;
            loginSecret = password.toUtf8();
        }
        sendRequest(signup ? "REGISTER" : "LOGIN", {{"username", username}, {"password", password}});
    }
```

Client kiểm tra username và password trước khi gửi. Server vẫn phải kiểm tra lại vì client khác có thể tự tạo JSON. `signup` quyết định chọn REGISTER hay LOGIN. Khi đăng ký thành công, signal `registered()` đưa giao diện về đăng nhập. Khi LOGIN thành công, `session.pilot` lấy tên từ response và QML tính lại `signedIn`. Nút đổi mật khẩu gọi `session.request("CHANGE_PASSWORD", ...)`, nút Sign out gọi `session.logout()`.

### 10.5. Gửi request

`sendRequest()` đặt `fields["cmd"]`, lưu tên lệnh trong `pending`, chuyển object thành JSON compact và nối CRLF. Nó bật writer và khởi động `deadline.start(15000)`, tức thời hạn 15 giây cho request.

Mỗi lần ghi, `outgoing.remove(0, n)` bỏ đúng số byte đã gửi. `writer->setEnabled(!outgoing.isEmpty())` tắt thông báo ghi khi hết dữ liệu. Đây là cách phía client xử lý partial send và tránh lặp sự kiện writable vô ích.

### 10.6. Nhận response và event

Mở [receive()](../src/TCP_Client/main.cpp#L126).

```cpp
    void receive() {
        char bytes[4096];
        int n = net_read(fd, bytes, sizeof bytes);
        if (n < 0) return reset("Lost connection to the server.");
        incoming.append(bytes, n);
        int end;
        while ((end = incoming.indexOf('\n')) >= 0) {
            if (end >= MAX_LINE_BYTES) return reset("Response too long.");
            if (end == 0 || incoming.at(end - 1) != '\r') return reset("Invalid message terminator.");
            auto reply = QJsonDocument::fromJson(incoming.left(end - 1)).object();
            incoming.remove(0, end + 1);
            if (reply["type"] == "evt") {
                if (reply["evt"] == "FORCE_LOGOUT") return reset("Your session has ended.", false);
                emit message(reply["evt"].toString(), reply["data"].toObject().toVariantMap());
                continue;
            }
            if (reply["type"] != "res" || pending.isEmpty()) return reset("Invalid response.");
            handleResponse(reply);
            if (fd < 0) return;
        }
        if (incoming.size() >= MAX_LINE_BYTES) reset("Response too long.");
    }
```

Mỗi lần đọc tối đa 4096 byte và thêm vào `incoming`. Vòng lặp tìm LF, kiểm tra CR, độ dài, tách JSON rồi loại phần đã dùng. Phần thiếu được giữ cho lần đọc sau. 4096 là kích thước mỗi lần đọc, không phải giới hạn tổng độ dài message.

- Nếu `type = "evt"`, xử lý riêng và tiếp tục vòng lặp. FORCE_LOGOUT kết thúc phiên và tắt retry.
- Nếu `type = "res"` và có lệnh đang chờ, gọi `handleResponse()`. Ví dụ `{"type":"res","code":1000,"msg":"OK"}` là phản hồi LOGOUT thành công.
- Nếu response không hợp lệ hoặc không có request tương ứng, client reset kết nối.

### 10.7. Vì sao không cần request ID?

Class Session giữ `QString pending`. Hàm `busy()` trả về `!pending.isEmpty()`. Khi gửi LOGIN, `pending = "LOGIN"` và client không gửi lệnh thông thường khác cho tới khi nhận phản hồi.

Trong [handleResponse()](../src/TCP_Client/main.cpp#L98), client dừng deadline, lưu tên lệnh từ `pending` rồi xóa `pending`. Nhờ chỉ có tối đa một request đang đợi, client biết response thuộc về lệnh nào. Event không lấy mất vị trí của response.

Khi đổi mật khẩu thành công, client thay `loginSecret` bằng `newSecret`. Khi LOGOUT thành công, client xóa thông tin đăng nhập và tên hiển thị. Khi LOGIN thất bại, client cũng quên thông tin dùng để tự kết nối lại.

### 10.8. Tự kết nối lại

Trong [reset()](../src/TCP_Client/main.cpp#L41), client tắt notifier, đóng fd, dừng deadline, dọn buffer và trạng thái chờ. Nếu đang có phiên hoặc đang thử khôi phục, còn thông tin đăng nhập, được phép thử lại và không chờ LOGOUT, client lên lịch LOGIN lại.

```cpp
retry.start(retryDelay);
retryDelay = qMin(30000, retryDelay * 2);
```

```text
Mất mạng → đợi 1 s → 2 s → 4 s → 8 s → 16 s → tối đa 30 s mỗi lần
```

Đây là exponential backoff. Khi đăng nhập thành công, thời gian chờ trở về 1 giây. Client giữ thông tin đăng nhập trong RAM để tạo LOGIN mới. Khi nhận FORCE_LOGOUT, `reset(..., false)` tắt retry để tránh hai máy đăng nhập lại và liên tục giành phiên của nhau.

<a id="c11"></a>
## Chương 11. Ghép toàn bộ kiến thức bằng một lần LOGIN

Hãy thử tự vẽ lại sơ đồ này và giải thích từng mũi tên, nhất là hai lần chuyển việc giữa main và worker.

```text
NGƯỜI DÙNG nhập username và password
    ↓
Main.qml          submit()
    ↓
main.cpp          authenticate() → sendRequest() → JSON + CRLF
    ↓
net.c             socket() → connect() nếu cần → send()
    ↓
══════════════════════ TCP ══════════════════════
    ↓
loop.c            poll() báo POLLIN → on_readable() → recv()
    ↓
linebuf.c         linebuf_commit() → linebuf_next()
    ↓
dispatch.c        dispatch_line()
    ↓
request.c         request_parse() kiểm tra JSON
    ↓
dispatch.c        COMMANDS[] → kiểm tra quyền và tham số
    ↓
session.c         cmd_login() → cache_find() → tạo Job
    ↓
pool.c            read_queue, main đặt busy = 1 và tiếp tục phục vụ
    ↓
WORKER THREAD
    ├── storage_user_get_credentials()
    ├── auth_hash()
    ├── auth_equal()
    └── push_result() → result_queue → write(eventfd)
                                          ↓
MAIN THREAD       poll() thức dậy → on_pool_results()
    ↓
session.c         session_on_result() → conn_find(fd, id)
    ↓             finish_login() → kiểm tra lại tài khoản và hash
dispatch.c        respond() → tạo JSON response
    ├── loop.c    conn_send_line() → flush_out() → send()
    └── log.c     log_request() → write_queue → writer
    ↓
session.c         nếu connection còn mở → attach() → xử lý phiên cũ
    ↓             conn_set_busy(conn, 0) → xử lý dòng đang chờ
══════════════════════ TCP ══════════════════════
    ↓
Client main.cpp   receive() → handleResponse() → cập nhật session.pilot
    ↓
Main.qml          signedIn thay đổi → giao diện đăng nhập thành công
```

Sơ đồ mô tả nhánh thành công. Khi dữ liệu chưa gửi hết, `flush_out()` có thể tiếp tục ở vòng POLLOUT sau. Việc writer ghi log và việc client đọc phản hồi có thể diễn ra độc lập.

<a id="c12"></a>
## Chương 12. Các trường hợp đã chạy thử

Server được biên dịch từ mã nguồn của project và chạy trên loopback trong thư mục tạm với hai TCP client, tài khoản giả, file dữ liệu và log riêng.

| Tình huống | Kết quả quan sát |
|---|---|
| A gửi REGISTER thiếu LF cuối, B gửi LOGOUT | B vẫn nhận 3001 |
| A gửi tiếp phần còn thiếu của REGISTER | 1000 |
| LOGOUT ngay sau REGISTER | 3001 |
| Gửi LOGIN và LOGOUT liên tiếp | 1000, 1000 |
| Đăng ký Huy, đăng nhập bằng huy | 1000, server trả tên Huy |
| Hai connection đăng nhập cùng tài khoản | Connection cũ nhận FORCE_LOGOUT rồi EOF |
| Đổi mật khẩu đúng | 1000 |
| Đăng nhập bằng mật khẩu cũ sau khi đổi | 3003 |
| Đăng nhập bằng mật khẩu mới | 1000 |
| Message chỉ có LF | 2000 |
| Gửi lại message đúng CRLF trên cùng connection | 1000 |
| Kiểm tra log LOGIN | Trường password được thay bằng `***` |

Các kết quả trên kiểm chứng những luồng cơ bản. Chưa chạy kiểm thử tải lớn, giả lập lỗi ổ đĩa, ép partial send hoặc chạy trực tiếp giao diện Qt. Phần giải thích các trường hợp đó dựa trên mã nguồn và bài giảng.

<a id="c13"></a>
## Chương 13. Câu hỏi luyện bảo vệ

### Nhóm 1. Socket và TCP

**1. Tại sao sử dụng TCP cho game này?**

Các thao tác đăng nhập, mua đồ, tấn công và cập nhật trạng thái cần dữ liệu tin cậy, đúng thứ tự. Game theo lượt phù hợp với đặc tính này.

**2. TCP có đảm bảo một lần send tương ứng một lần recv không?**

Không. TCP là byte stream. Project dùng CRLF và buffer riêng cho mỗi kết nối để xác định ranh giới message.

**3. Nếu một message bị chia thành ba lần recv thì sao?**

Dữ liệu được tích lũy trong LineBuf tới khi nhận đủ CRLF, trong giới hạn cho phép.

**4. Nếu một lần recv nhận được ba message thì sao?**

`process_lines()` gọi `linebuf_next()` nhiều lần tới khi hết message hoàn chỉnh hoặc connection chuyển sang busy hay closing.

**5. Nếu send chỉ gửi được một phần thì sao?**

Server cập nhật offset, giữ lại dữ liệu chưa gửi và chờ POLLOUT nếu chưa thể gửi tiếp.

**6. recv() trả về 0 có ý nghĩa gì?**

Khi yêu cầu đọc số byte dương trên TCP, kết quả 0 cho biết peer đã kết thúc chiều gửi.

### Nhóm 2. I/O Multiplexing

**7. Tại sao chọn poll()?**

Một main thread theo dõi nhiều socket mà không cần tạo một thread cho từng client. Mảng pollfd tránh giới hạn FD_SETSIZE của cách dùng select thông thường.

**8. poll() có hạn chế gì?**

Phải kiểm tra mảng descriptor mỗi vòng. Project còn duyệt bảng connection để tạo lại mảng theo dõi nên chi phí tăng khi số descriptor tăng.

**9. Tại sao vừa dùng poll() vừa dùng non-blocking?**

poll giúp chờ readiness hiệu quả. Non-blocking giúp thao tác I/O không giữ event loop khi chưa thể tiếp tục.

**10. Tại sao chỉ đăng ký POLLOUT khi còn dữ liệu?**

Để tránh poll trả về liên tục khi socket writable nhưng không có dữ liệu cần gửi.

### Nhóm 3. Thread pool

**11. Server có bao nhiêu thread?**

Mặc định có một main thread, hai worker xử lý xác thực và một writer.

**12. Đã có poll() sao còn cần thread pool?**

poll giải quyết việc chờ I/O. Băm mật khẩu tiêu tốn CPU và ghi file có thể mất thời gian nên được giao cho các luồng riêng.

**13. Mutex và condition variable khác nhau thế nào?**

Mutex bảo vệ dữ liệu chia sẻ. Condition variable cho phép luồng ngủ tới khi điều kiện công việc có thể thỏa mãn. Khi thức dậy phải kiểm tra lại điều kiện dưới mutex.

**14. Worker trả kết quả về main bằng cách nào?**

Worker đưa Job vào result_queue rồi ghi vào eventfd để đánh thức main đang chờ poll.

**15. Vì sao cần connection ID ngoài fd?**

Linux có thể cấp lại fd sau khi đóng. ID giúp tránh áp dụng kết quả worker cho kết nối mới.

### Nhóm 4. Tài khoản

**16. Server lưu phiên đăng nhập bằng cách nào?**

Liên kết hai chiều giữa Conn và User. Mỗi User có tối đa một connection là phiên hiện tại.

**17. Hai client đăng ký cùng username thì sao?**

Main giữ chỗ trong cache bằng pending trước khi giao việc cho worker. Yêu cầu sau thấy tên đã tồn tại.

**18. Hai client đăng nhập cùng tài khoản thì sao?**

Phiên mới thay thế phiên cũ. Server gửi FORCE_LOGOUT cho phiên cũ rồi đóng connection cũ.

**19. Tại sao kiểm tra lại hash khi worker đã xác thực đúng?**

Để xác nhận mật khẩu chưa bị thay đổi trong lúc worker xử lý.

**20. Tại sao ghi file tạm rồi rename?**

Để giảm nguy cơ file chính bị mất hoặc ghi dở khi ghi bản cập nhật thất bại.

**21. Đăng nhập có đọc file tài khoản mỗi lần không?**

Không. Server nạp tài khoản lên RAM khi khởi động, worker truy cập danh sách Account trong RAM.

**22. Bảo mật mật khẩu hiện tại có hạn chế gì?**

Server lưu kết quả PBKDF2 với salt nhưng TCP hiện chưa dùng TLS, nên trường mật khẩu trên đường truyền chưa được mã hóa.

<a id="c14"></a>
## Chương 14. Kế hoạch học trong 5 buổi

Nên bắt đầu từ đường đi của byte rồi mới đọc pool.c và storage.c. Khi biết Job được tạo ở đâu và kết quả quay về đâu, việc theo dõi các luồng sẽ dễ hơn.

### Buổi 1. TCP socket cơ bản (1,5–2 giờ)

1. [Lecture 03](../../lecture/Lec03.SocketAPIIntroduction.md) và [Lecture 04](../../lecture/Lec04.ElementarySocketsProgramming.md).
2. [main.c](../src/TCP_Server/main.c) và [net.c](../src/TCP_Client/net.c).
3. [open_listener()](../src/TCP_Server/loop.c#L276) và [on_accept()](../src/TCP_Server/loop.c#L228).

**Tự kiểm tra.** Vẽ được socket → bind → listen → accept → recv → send và chỉ ra fd nào dùng để lắng nghe.

### Buổi 2. Event loop và truyền dòng (2–3 giờ)

1. [Lecture 06](../../lecture/Lec06.IOMultiplexing.md) và [Lecture 07](../../lecture/Lec07.AdvancedIO.md).
2. [conn.h](../src/TCP_Server/conn.h) và [nonblocking.h](../src/common/nonblocking.h).
3. [linebuf.c](../src/common/linebuf.c) và [loop.c](../src/TCP_Server/loop.c).

**Tự kiểm tra.** Giải thích poll, EAGAIN, partial send, partial receive và CRLF. Tự vẽ buffer sau ba lần recv ở chương 4.

### Buổi 3. Protocol và tài khoản (2 giờ)

1. [protocol.h](../src/common/protocol.h) và [protocol.c](../src/common/protocol.c).
2. [request.c](../src/TCP_Server/request.c) và [dispatch.c](../src/TCP_Server/dispatch.c).
3. [cache.c](../src/TCP_Server/cache.c) và [session.c](../src/TCP_Server/session.c).

**Tự kiểm tra.** Lần theo REGISTER, LOGIN, LOGOUT và CHANGE_PASSWORD. Chỉ ra lúc nào state, busy và hai con trỏ phiên thay đổi.

### Buổi 4. Đa luồng và lưu trữ (3–4 giờ)

1. [Lecture 05](../../lecture/Lec05.ConcurentServer.md).
2. [pool.h](../src/TCP_Server/pool.h) và [pool.c](../src/TCP_Server/pool.c).
3. [auth.c](../src/TCP_Server/auth.c), [storage.c](../src/TCP_Server/storage.c) và [log.c](../src/TCP_Server/log.c).

**Tự kiểm tra.** Vẽ main, worker, writer, các queue và eventfd. Giải thích điều gì xảy ra nếu client ngắt kết nối khi đang chờ xác thực.

### Buổi 5. Client và luyện bảo vệ (1,5–2 giờ)

1. [main.cpp](../src/TCP_Client/main.cpp).
2. [Main.qml](../src/TCP_Client/Main.qml).
3. [Báo cáo](report/report.tex).

**Tự kiểm tra.** Giải thích trọn vẹn một lần đăng nhập từ lúc người dùng nhấn nút tới khi giao diện nhận kết quả. Sau đó thử trả lời 22 câu ở chương 13 mà không nhìn đáp án.

### Thứ tự ưu tiên khi ít thời gian

| Ưu tiên | Nội dung | File |
|---:|---|---|
| 1 | Event loop, poll, non-blocking | loop.c |
| 2 | TCP stream, CRLF, partial send/recv | linebuf.c, loop.c |
| 3 | Thread pool, mutex, condition variable, eventfd | pool.c |
| 4 | LOGIN, REGISTER, quản lý phiên | session.c |
| 5 | Connection, User, Account | conn.h, cache.h, storage.c |
| 6 | Lưu file và băm mật khẩu | storage.c, auth.c |
| 7 | JSON và phân phối lệnh | request.c, dispatch.c |
| 8 | Client Qt và reconnect | net.c, main.cpp |
| 9 | Log và shutdown | log.c, main.c |

**Ba file nên hiểu sâu nhất là [loop.c](../src/TCP_Server/loop.c), [pool.c](../src/TCP_Server/pool.c) và [session.c](../src/TCP_Server/session.c).** Riêng nền tảng và tài khoản đã bao gồm kiến thức của nhiều chương lecture, cùng quản lý vòng đời bộ nhớ, đồng bộ luồng, lưu trữ file và giao diện bất đồng bộ. Nếu chỉ còn thời gian luyện một tình huống, hãy dùng [sơ đồ LOGIN](#c11) để nối các phần này với nhau.
