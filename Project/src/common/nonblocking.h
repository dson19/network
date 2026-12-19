#ifndef NONBLOCKING_H
#define NONBLOCKING_H

#include <fcntl.h>

static inline int set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

#endif
