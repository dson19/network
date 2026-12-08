#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int net_open(const char *address, unsigned short port);
int net_ready(int fd);
/* Positive byte count, zero for would-block, negative for closure/error. */
int net_write(int fd, const char *data, size_t len);
int net_read(int fd, char *data, size_t len);
void net_close(int fd);
#ifdef __cplusplus
}
#endif
