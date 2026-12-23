/*
 * Vòng lặp chính: 1 luồng dùng poll theo dõi socket lắng nghe, mọi socket
 * client, eventfd của pool và signalfd (SIGINT/SIGTERM).
 * Đây là luồng duy nhất đọc/sửa state (kết nối, phiên, tài khoản trong RAM).
 */
#include "conn.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include "cache.h"
#include "dispatch.h"
#include "log.h"
#include "nonblocking.h"
#include "pool.h"
#include "session.h"
#include "team.h"
#include "match.h"

static const Config *g_cfg;
static Conn **g_conns;          /* chỉ mục theo fd */
static size_t g_conns_cap;
static uint64_t g_next_id = 1;
static Conn *g_dead;            /* đã đóng, giải phóng cuối mỗi vòng */
static int g_reserve_fd = -1;   /* fd dự phòng để xử lý EMFILE */

enum { POLL_LISTENER, POLL_WORKERS, POLL_SIGNALS, POLL_CLIENTS };
// Cho các module khác đọc cấu hình đang dùng trong vòng lặp server.
const Config *server_config(void)
{
    return g_cfg;
}

/* ----------------------------- tiện ích ----------------------------- */
// Tìm kết nối đã gửi Job. Trả NULL nếu nó đã đóng hoặc fd đã thuộc về client khác.
Conn *conn_find(int fd, uint64_t id)
{
    if (fd < 0 || (size_t)fd >= g_conns_cap)
        return NULL;
    Conn *c = g_conns[fd];
    return (c && c->id == id && c->state != CS_CLOSING) ? c : NULL;  // Kernel có thể cấp lại cùng fd cho người khác nên phải so cả id.
}
// Mở rộng bảng g_conns để có thể dùng trực tiếp fd làm chỉ số tra cứu.
static int ensure_slot(int fd)
{
    if ((size_t)fd < g_conns_cap)
        return 0;
    size_t cap = g_conns_cap ? g_conns_cap : 1024;
    while (cap <= (size_t)fd)
        cap *= 2;
    Conn **nc = realloc(g_conns, cap * sizeof *nc);
    if (!nc)
        return -1;
    memset(nc + g_conns_cap, 0, (cap - g_conns_cap) * sizeof *nc);  // Chỉ đặt các ô mới về NULL, giữ nguyên các kết nối cũ.
    g_conns = nc;
    g_conns_cap = cap;
    return 0;
}

/* ------------------------------ gửi ------------------------------ */
// Thử gửi phần còn lại trong buffer. Nếu kernel tạm hết chỗ, giữ nguyên phần chưa gửi.
static void flush_out(Conn *c)
{
    while (c->out_off < c->out_len) {
        ssize_t n = send(c->fd, c->out + c->out_off, c->out_len - c->out_off, MSG_NOSIGNAL);  // Bắt đầu tại byte chưa gửi đầu tiên, chặn SIGPIPE riêng cho lần gửi.
        if (n > 0) {
            c->out_off += (size_t)n;  // Chỉ tiến qua số byte kernel đã nhận.
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;  // Giữ phần còn lại để chờ POLLOUT.
        conn_close(c, errno == ECONNRESET || errno == EPIPE ? "reset" : "send_error");
        return;
    }
    if (c->out_off == c->out_len)
        c->out_off = c->out_len = 0;
}
// Nối JSON và CRLF vào cuối dữ liệu chờ gửi rồi thử gửi ngay.
void conn_send_line(Conn *c, const char *line)
{
    if (c->state == CS_CLOSING)
        return;
    size_t n = strlen(line);
    size_t pending = c->out_len - c->out_off;  // Chỉ tính phần còn tồn đọng, loại các byte đã gửi.
    if (pending + n + 2 > g_cfg->send_buffer_max) {  // Cộng thêm hai byte CRLF khi kiểm tra giới hạn mỗi client.
        conn_close(c, "send_buffer_full");  // Nếu client nhận quá chậm và vượt giới hạn buffer, server đóng riêng kết nối đó.
        return;
    }
    if (c->out_off > 0) {                  /* dồn phần chưa gửi về đầu buffer */
        memmove(c->out, c->out + c->out_off, pending);  // Hai vùng trong cùng buffer có thể chồng lên nhau.
        c->out_off = 0;
        c->out_len = pending;
    }
    if (c->out_len + n + 2 > c->out_cap) {
        size_t cap = c->out_cap ? c->out_cap : 4096;
        while (cap < c->out_len + n + 2)
            cap *= 2;
        char *nb = realloc(c->out, cap);
        if (!nb) {
            conn_close(c, "out_of_memory");
            return;
        }
        c->out = nb;
        c->out_cap = cap;
    }
    memcpy(c->out + c->out_len, line, n);
    memcpy(c->out + c->out_len + n, "\r\n", 2);  // Đánh dấu kết thúc bản tin vì TCP chỉ giữ thứ tự byte.
    c->out_len += n + 2;
    flush_out(c);
}

/* --------------------------- đóng kết nối --------------------------- */
// Đóng socket và gỡ khỏi bảng tra cứu ngay, nhưng giữ Conn đến cuối vòng poll.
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
    for (int i = 0; i < 16 && recv(c->fd, junk, sizeof junk, MSG_DONTWAIT) > 0; i++)  // Giới hạn 16 lần đọc không chờ để không giữ event loop.
        ;
    close(c->fd);
    g_conns[c->fd] = NULL;

    char what[64];
    snprintf(what, sizeof what, "DISCONNECT %s", reason);
    log_conn(c, what);

    c->next_dead = g_dead;  // Nối phần tử mới vào trước danh sách chờ dọn.
    g_dead = c;  // Nhờ vậy hàm đang xử lý sự kiện vẫn có thể kiểm tra trạng thái sau khi gửi lỗi.
}
// Gỡ phiên và giải phóng các Conn đã đóng sau khi xử lý xong lượt sự kiện hiện tại.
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

/* ------------------------------ nhận ------------------------------ */
// Báo lỗi 2000 rồi đóng kết nối vì buffer đã đầy mà chưa tìm được cuối dòng.
static void message_too_long(Conn *c)
{
    free(c->req_text);
    c->req_text = strdup("(message too long)");
    respond(c, RC_SYNTAX_ERROR, NULL, NULL);
    conn_close(c, "too_long");
}

/* Xử lý các message hoàn chỉnh đang có trong buffer nhận. */
static void process_lines(Conn *c)
{
    char line[LINEBUF_CAP + 1];            /* không dùng static: hàm có thể được gọi lồng */
    while (c->state != CS_CLOSING && !c->busy) {
        size_t len;
        int r = linebuf_next(&c->in, line, sizeof line, &len);  // Mỗi lần chỉ lấy một dòng, giữ phần đuôi cho lần sau.
        if (r == 0)
            return;
        if (r == -1) {
            message_too_long(c);
            return;
        }
        dispatch_line(c, line, r == -2 ? 0 : len);  // LF đơn trả -2 nên truyền độ dài 0 để parser báo lỗi cú pháp.
    }
}
// Tạm dừng xử lý lệnh của một client khi đợi worker và tiếp tục khi có kết quả.
void conn_set_busy(Conn *c, int busy)
{
    if (c->state == CS_CLOSING)
        return;
    c->busy = busy;
    if (!busy)
        process_lines(c);  // Byte có thể đã nằm trong RAM nên không chờ POLLIN mới.
}
// Đọc các byte sẵn có vào LineBuf, tách dòng và chuyển cho dispatcher.
static void on_readable(Conn *c)
{
    while (c->state != CS_CLOSING && !c->busy) {  // Dừng khi hết dữ liệu, khi phải chờ Job hoặc khi peer đã ngắt kết nối.
        size_t avail;
        char *p = linebuf_space(&c->in, &avail);
        if (avail == 0) {                  /* đầy mà process_lines không lấy ra được gì */
            message_too_long(c);
            return;
        }
        ssize_t n = recv(c->fd, p, avail, 0);  // Ghi trực tiếp vào phần trống, dùng kiểu có dấu để nhận lỗi -1.
        if (n > 0) {
            linebuf_commit(&c->in, (size_t)n);
            process_lines(c);
            continue;
        }
        if (n == 0) {  // Yêu cầu đọc có độ dài dương nên 0 báo EOF.
            conn_close(c, "closed");
            return;
        }
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK)  // Socket non-blocking tạm thời không còn gì để đọc.
            return;
        conn_close(c, errno == ECONNRESET ? "reset" : "recv_error");
        return;
    }
}

/* ------------------------------ accept ------------------------------ */
// Nhận hết kết nối đang chờ trên listener và tạo một Conn riêng cho mỗi fd mới.
static void on_accept(int lfd)
{
    for (;;) {
        struct sockaddr_in addr;
        socklen_t alen = sizeof addr;
        int fd = accept(lfd, (struct sockaddr *)&addr, &alen);  // fd mới dùng để trao đổi, lfd vẫn tiếp tục lắng nghe.
        if (fd < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EMFILE || errno == ENFILE) {
                /* Hết fd: nhả fd dự phòng để accept rồi đóng ngay. */
                if (g_reserve_fd >= 0) {
                    close(g_reserve_fd);
                    int tmp = accept(lfd, NULL, NULL);  // Lấy một kết nối khỏi hàng chờ mà không cần địa chỉ.
                    if (tmp >= 0)
                        close(tmp);
                    g_reserve_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
                }
                log_server("ACCEPT_FAILED too many open files");
            }
            return;                        /* EAGAIN: đã nhận hết */
        }

        if (set_nonblocking(fd) < 0) {  // Trên Linux socket mới cần được đặt non-blocking riêng.
            close(fd);
            continue;
        }
        Conn *c = calloc(1, sizeof *c);
        if (!c || ensure_slot(fd) != 0) {
            free(c);
            close(fd);
            continue;
        }
        c->fd = fd;
        c->id = g_next_id++;  // Lấy ID hiện tại rồi tăng cho lần kết nối sau.
        c->state = CS_CONNECTED;
        linebuf_init(&c->in);
        char ip[INET_ADDRSTRLEN] = "?";
        inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof ip);
        snprintf(c->peer, sizeof c->peer, "%s:%u", ip, (unsigned)ntohs(addr.sin_port));  // Port đến từ mạng nên đổi về thứ tự byte của máy.

        g_conns[fd] = c;
        log_conn(c, "CONNECT");
    }
}

/* ------------------------------ khởi động ------------------------------ */
// Tạo socket lắng nghe TCP IPv4 bằng socket, bind và listen. Trả fd hoặc -1 nếu lỗi.
static int open_listener(const Config *cfg)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }
    if (set_nonblocking(fd) < 0) {
        perror("fcntl");
        close(fd);
        return -1;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);  // Hỗ trợ bind lại khi restart còn các kết nối TCP cũ.

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)cfg->port);  // Chuyển port 16 bit sang thứ tự byte mạng.
    if (inet_pton(AF_INET, cfg->bind_address, &addr.sin_addr) != 1) {
        fprintf(stderr, "invalid bind_address: %s\n", cfg->bind_address);
        close(fd);
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(fd, SOMAXCONN) != 0) {  // bind gắn IP và port, listen mở hàng đợi chờ accept nếu bind thành công.
        perror("bind/listen");
        close(fd);
        return -1;
    }

    socklen_t alen = sizeof addr;
    getsockname(fd, (struct sockaddr *)&addr, &alen);  // Đọc lại cổng thực, nhất là khi cấu hình port 0.
    int port = ntohs(addr.sin_port);
    printf("Server listening on %s:%d\n", cfg->bind_address, port);
    fflush(stdout);
    log_server("START port=%d", port);

    return fd;
}
// Đọc thông báo eventfd rồi lấy các Job đã xong từ result_queue để main xử lý.
static void on_pool_results(int result_fd)
{
    uint64_t cnt;
    while (read(result_fd, &cnt, sizeof cnt) > 0)  // Đọc đến khi hết thông báo, nhiều lần đánh thức có thể gộp lại.
        ;
    Job *job = pool_take_results();
    while (job) {
        Job *next = job->next;  // Lưu liên kết kế trước khi handler giải phóng Job hiện tại.
        job->next = NULL;
        session_on_result(job);              /* giải phóng hoặc gửi tiếp job */
        job = next;
    }
}
// Thông báo dừng server cho các phiên đang hoạt động rồi đóng toàn bộ kết nối.
static void shutdown_all(int sig)
{
    log_server("SHUTDOWN signal=%d", sig);
    for (size_t fd = 0; fd < g_conns_cap; fd++) {
        Conn *conn = g_conns[fd];
        if (conn && conn->state != CS_CLOSING) {
            if (conn->user) session_force_logout(conn, "SHUTDOWN");
            conn_close(conn, "shutdown");
        }
    }
    free_dead();
}
// Ghép các socket đang hoạt động vào mảng pollfd. Trả số phần tử thực sự cần theo dõi.
static nfds_t add_client_sockets(struct pollfd *fds)
{
    nfds_t count = POLL_CLIENTS;  // Chừa ba ô đầu cho listener, eventfd và signalfd.
    for (size_t fd = 0; fd < g_conns_cap; fd++) {
        Conn *conn = g_conns[fd];
        if (!conn) continue;
        /* Khi chờ worker, vẫn theo dõi EOF mà không đọc thêm request. */
        short events = conn->busy ? POLLRDHUP : POLLIN;  // Khi busy chỉ chờ peer đóng chiều gửi, bình thường chờ đọc.
        if (conn->out_off < conn->out_len) events |= POLLOUT;  // Chỉ chờ ghi nếu còn byte, tránh poll thức liên tục.
        fds[count++] = (struct pollfd){ .fd = conn->fd, .events = events };  // Ghi ô hiện tại rồi tăng số phần tử sử dụng.
    }
    return count;
}
// Xử lý các cờ revents của một client. Một lần poll có thể báo nhiều cờ cùng lúc.
static void handle_client_events(Conn *conn, short events)
{
    if (!conn) return;
    if (events & POLLRDHUP) {
        conn_close(conn, "closed");
        return;
    }
    /* POLLIN và POLLHUP có thể cùng xuất hiện khi còn dữ liệu cuối. */
    if (events & POLLIN)
        on_readable(conn);
    else if (events & (POLLERR | POLLHUP | POLLNVAL))
        conn_close(conn, "hangup");
    if (conn->state != CS_CLOSING && (events & POLLOUT))  // on_readable có thể vừa đóng socket, phải kiểm tra lại.
        flush_out(conn);
}
// Vòng lặp chính theo dõi listener, socket client, kết quả worker và tín hiệu dừng.
int loop_run(const Config *cfg)
{
    g_cfg = cfg;  // Main là luồng duy nhất cập nhật Conn và phiên. Các việc chậm được giao qua queue.

    /* SIGINT/SIGTERM đã bị chặn ở main (trước khi tạo luồng); nhận qua signalfd. */
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    int signal_fd = signalfd(-1, &set, SFD_NONBLOCK | SFD_CLOEXEC);  // Đưa tín hiệu vào poll và tránh kế thừa fd khi exec.

    int result_fd;
    if (signal_fd < 0)
        return -1;
    if (pool_start(cfg, &result_fd) != 0) {
        close(signal_fd);
        return -1;
    }

    int listener_fd = open_listener(cfg);
    if (listener_fd < 0) {
        pool_stop();
        close(signal_fd);
        return -1;
    }
    g_reserve_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);

    struct pollfd *fds = NULL;
    size_t fds_cap = 0;
    int sig = 0;
    int rc = 0;
    while (!sig) {
        size_t cap = POLL_CLIENTS + g_conns_cap;
        if (cap > fds_cap) {
            struct pollfd *nfds = realloc(fds, cap * sizeof *nfds);
            if (!nfds) {
                perror("realloc pollfd");
                rc = -1;
                break;
            }
            fds = nfds;
            fds_cap = cap;
        }

        fds[POLL_LISTENER] = (struct pollfd){ .fd = listener_fd, .events = POLLIN };
        fds[POLL_WORKERS] = (struct pollfd){ .fd = result_fd, .events = POLLIN };
        fds[POLL_SIGNALS] = (struct pollfd){ .fd = signal_fd, .events = POLLIN };
        nfds_t count = add_client_sockets(fds);

        if (poll(fds, count, match_timers()) < 0) {  // Timeout lấy từ mốc thời gian gần nhất, đơn vị mili giây.
            if (errno == EINTR)
                continue;
            perror("poll");
            rc = -1;
            break;
        }
        if (fds[POLL_SIGNALS].revents & POLLIN) {
            struct signalfd_siginfo si;
            if (read(signal_fd, &si, sizeof si) == sizeof si) {
                sig = (int)si.ssi_signo;
                break;
            }
        }
        match_timers();

        /* Xử lý EOF trước khi dùng kết quả xác thực trong cùng vòng poll. */
        for (nfds_t i = POLL_CLIENTS; i < count; i++)
            if (fds[i].revents)
                handle_client_events(g_conns[fds[i].fd], fds[i].revents);  // Tra theo fd thật của phần tử, không lấy i làm fd.
        if (fds[POLL_WORKERS].revents & POLLIN)
            on_pool_results(result_fd);
        /* Nhận kết nối cuối cùng để fd vừa đóng không bị dùng lại giữa vòng. */
        if (fds[POLL_LISTENER].revents & POLLIN)
            on_accept(listener_fd);
        free_dead();
    }

    close(listener_fd);
    shutdown_all(sig);
    /* Hoàn tất các thay đổi đã xếp hàng trước khi dừng writer. */
    while (session_saving()) {
        struct pollfd result = { .fd = result_fd, .events = POLLIN };  // Khi dừng chỉ cần theo dõi thông báo từ pool.
        if (poll(&result, 1, -1) < 0 && errno == EINTR) continue;
        on_pool_results(result_fd);
    }
    team_clear();
    pool_stop();                           /* chờ luồng ghi file ghi hết */
    if (g_reserve_fd >= 0)
        close(g_reserve_fd);
    close(signal_fd);
    free(g_conns);
    free(fds);
    return rc;
}
