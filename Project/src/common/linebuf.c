#include "linebuf.h"

#include <string.h>
// Đánh dấu buffer của kết nối mới là rỗng.
void linebuf_init(LineBuf *lb)
{
    lb->len = 0;
}
// Trả địa chỉ để recv ghi tiếp sau phần dữ liệu dở và số byte còn trống qua *avail.
char *linebuf_space(LineBuf *lb, size_t *avail)
{
    *avail = LINEBUF_CAP - lb->len;
    return lb->data + lb->len;
}
// Ghi nhận n byte vừa được recv ghi vào vùng do linebuf_space trả về.
void linebuf_commit(LineBuf *lb, size_t n)
{
    lb->len += n;
}
// Tách một dòng kết thúc bằng CRLF ra out và giữ phần còn lại cho lần gọi sau.
int linebuf_next(LineBuf *lb, char *out, size_t out_cap, size_t *out_len)
{   // Trả 1 nếu đủ dòng, 0 nếu cần thêm byte, -1 nếu đầy và -2 nếu gặp LF đơn.
    char *nl = memchr(lb->data, '\n', lb->len);  // Tìm LF trong đúng len byte vì dữ liệu TCP chưa có NUL.
    if (nl == NULL)
        return lb->len == LINEBUF_CAP ? -1 : 0;

    size_t consumed = (size_t)(nl - lb->data) + 1;  // Hiệu hai con trỏ là vị trí LF, cộng một để bỏ luôn LF.
    int has_crlf = consumed >= 2 && lb->data[consumed - 2] == '\r';  // Cần hai byte mới kiểm tra được CR ngay trước LF.
    size_t n = consumed - (has_crlf ? 2 : 1);  // Độ dài nội dung sau khi bỏ dấu kết thúc.
    if (n >= out_cap)              /* không xảy ra khi out_cap >= LINEBUF_CAP */
        n = out_cap - 1;

    memcpy(out, lb->data, n);
    out[n] = '\0';
    *out_len = n;

    lb->len -= consumed;
    memmove(lb->data, lb->data + consumed, lb->len);  // Vùng nguồn và đích có thể chồng nhau khi còn nhiều dòng.
    return has_crlf ? 1 : -2;
}
