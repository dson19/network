#include "cache.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Bảng băm nối chuỗi: username (chữ thường) -> User. */
#define BUCKETS 4096

static User *table[BUCKETS];
// Tính chỉ số bucket từ username. Chuẩn hóa chữ hoa để Huy và huy cùng vào một bucket.
static unsigned hash_name(const char *s)
{
    unsigned h = 5381;                    /* djb2 */
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        h = h * 33 + c;  // Trộn byte hiện tại với kết quả của tiền tố.
    }
    return h % BUCKETS;
}
// Khởi tạo bảng tra cứu username trước khi nạp tài khoản từ storage.
void cache_init(void)
{
    memset(table, 0, sizeof table);
}
// Giải phóng tất cả User, kể cả những người dùng đang offline.
void cache_free(void)
{
    for (int i = 0; i < BUCKETS; i++) {
        User *u = table[i];
        while (u != NULL) {
            User *next = u->next;  // Đọc next trước vì sau free không được truy cập u nữa.
            free(u);
            u = next;
        }
        table[i] = NULL;
    }
}
// Tìm User theo tên trong một bucket. Trả NULL nếu không có tên tương ứng.
User *cache_find(const char *username)
{
    for (User *u = table[hash_name(username)]; u != NULL; u = u->next)
        if (strcasecmp(u->username, username) == 0)
            return u;
    return NULL;
}
// Thêm User vào đầu chuỗi của bucket. Bên gọi kiểm tra trùng tên trước khi thêm.
User *cache_add(int64_t id, const char *username, int locked)
{
    User *u = calloc(1, sizeof *u);
    if (u == NULL)
        return NULL;
    u->id = id;
    strncpy(u->username, username, USERNAME_MAX);  // Mảng còn một byte NUL do calloc đã đặt trước.
    u->locked = locked;
    unsigned b = hash_name(username);
    u->next = table[b];
    table[b] = u;
    return u;
}
// Gỡ đúng User khỏi chuỗi rồi giải phóng, ví dụ khi cần hủy chỗ đăng ký bị lỗi.
void cache_remove(User *u)
{
    User **pp = &table[hash_name(u->username)];  // pp trỏ vào ô đang giữ địa chỉ User, ban đầu là đầu bucket.
    while (*pp != NULL && *pp != u)
        pp = &(*pp)->next;  // Chuyển sang địa chỉ trường next của nút trước.
    if (*pp == u) {
        *pp = u->next;  // Nối tắt qua u, cùng một cách cho cả nút đầu và nút giữa.
        free(u);
    }
}
