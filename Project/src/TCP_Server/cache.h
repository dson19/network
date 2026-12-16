#ifndef CACHE_H
#define CACHE_H

#include <stdint.h>

#include "protocol.h"

struct Conn;


/*
 * Tài khoản nạp từ file lên RAM, tồn tại cả khi offline.
 * Không giữ hash mật khẩu: worker lấy từ danh sách Account trong RAM khi cần kiểm tra.
 */
typedef struct User {
    int64_t       id;                     /* 0 khi đang chờ cấp (REGISTER) */
    char          username[USERNAME_MAX + 1];
    int           locked;
    int           pending;                /* 1: tên đang được giữ chỗ cho REGISTER */
    struct Conn  *conn;                   /* phiên hiện tại, NULL = offline */
    struct Team  *team;
    struct User  *next;                   /* nối chuỗi trong bảng băm */
} User;

void  cache_init(void);
void  cache_free(void);

/* Tìm theo tên, không phân biệt hoa thường. */
User *cache_find(const char *username);

/* Thêm tài khoản; trả về NULL nếu hết bộ nhớ. */
User *cache_add(int64_t id, const char *username, int locked);

void  cache_remove(User *u);


#endif
