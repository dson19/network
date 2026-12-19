#include "net.h"
#include "nonblocking.h"
#include <arpa/inet.h>
#include <errno.h>
#include <sys/socket.h>
#include <unistd.h>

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
