#include "log.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "cJSON.h"
#include "cache.h"
#include "pool.h"
// Đặt múi giờ Việt Nam cho các bản ghi trước khi khởi động worker.
void log_set_timezone(void)
{
    setenv("TZ", "Asia/Ho_Chi_Minh", 1);
    tzset();
}

typedef struct {
    char  *buf;
    size_t len, cap;
} Str;
// Nối n byte vào chuỗi động, tăng dung lượng khi cần và luôn chừa chỗ cho NUL.
static void put(Str *s, const char *p, size_t n)
{
    if (s->len + n + 1 > s->cap) {
        size_t cap = s->cap ? s->cap : 256;
        while (s->len + n + 1 > cap)
            cap *= 2;
        char *nb = realloc(s->buf, cap);  // Con trỏ tạm giữ nguyên buffer cũ nếu realloc lỗi.
        if (!nb)
            return;
        s->buf = nb;
        s->cap = cap;
    }
    memcpy(s->buf + s->len, p, n);
    s->len += n;
    s->buf[s->len] = '\0';
}

/* Dòng đã qua kiểm tra JSON. Giữ nguyên khoảng trắng và cách viết của client.
 * Dùng cJSON để nhận cả khóa có escape và bỏ qua toàn bộ giá trị nhạy cảm. */
char *log_mask_request(const char *line)
{
    Str result = {0};
    const char *start = line;
    const char *p = line;
    while ((p = strchr(p, '"')) != NULL) {
        const char *end;
        cJSON *token = cJSON_ParseWithOpts(p, &end, 0);  // Đọc một chuỗi JSON, kể cả tên khóa viết bằng escape.
        if (!cJSON_IsString(token)) {
            cJSON_Delete(token);
            goto failed;
        }
        const char *key = token->valuestring;
        p = end + strspn(end, " \t\r");  // Bỏ khoảng trắng để tìm dấu hai chấm sau khóa.
        int secret = *p == ':' && (strcasestr(key, "password") ||  // Chỉ coi là tên trường khi sau nó có dấu hai chấm.
                     !strcasecmp(key, "pass_hash") || !strcasecmp(key, "salt"));
        cJSON_Delete(token);
        if (!secret) continue;

        p++;
        p += strspn(p, " \t\r");
        cJSON *value = cJSON_ParseWithOpts(p, &end, 0);  // Dùng parser để tìm hết giá trị kể cả khi nó chứa dấu nháy.
        if (!value) goto failed;
        cJSON_Delete(value);
        put(&result, start, (size_t)(p - start));  // Chép phần an toàn ngay trước giá trị nhạy cảm.
        put(&result, "\"***\"", 5);
        start = p = end;  // Bắt đầu đoạn nguyên văn tiếp theo sau phần bí mật.
    }
    put(&result, start, strlen(start));
    return result.buf;

failed:
    free(result.buf);
    return strdup("?");  // Trả chuỗi thay thế độc lập có thể free.
}

/* Như HW4: \r \n viết thành 2 ký tự; ký tự điều khiển và '$' đổi thành '?'. */
static void put_field(Str *s, const char *text)
{
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == '\r')
            put(s, "\\r", 2);
        else if (*p == '\n')
            put(s, "\\n", 2);
        else if (*p < 0x20 || *p == 0x7f || *p == '$')
            put(s, "?", 1);
        else
            put(s, (const char *)p, 1);
    }
}
// Thêm thời điểm phát sinh sự kiện theo giờ địa phương vào đầu bản ghi.
static void put_time(Str *s)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);  // Chuyển theo TZ đã đặt vào struct do bên gọi giữ.
    strftime(ts, sizeof ts, "[%d/%m/%Y %H:%M:%S]", &tm);
    put(s, ts, strlen(ts));
}
// Chuyển chuỗi đã ghép sang writer để main không phải chờ ghi đĩa.
static void submit(Str *s)
{
    if (!s->buf)
        return;
    put(s, "\n", 1);
    Job *j = pool_running() ? job_new(JOB_W_LOG) : NULL;
    if (!j) {
        free(s->buf);
        return;
    }
    j->text = s->buf;                      /* job giữ buffer, writer giải phóng */
    pool_submit_write(j);
}
// Ghép thời gian, địa chỉ, danh tính, request đã che bí mật và kết quả thành một dòng.
void log_request(const Conn *c, int code, const char *msg)
{
    Str s = {0};
    char res[160];
    put_time(&s);
    put(&s, "$", 1);
    put_field(&s, c->peer);
    put(&s, "$", 1);
    put_field(&s, c->user ? c->user->username : "-");  // LOGIN ghi trước attach nên có thể dùng dấu gạch ngang.
    put(&s, "$", 1);
    put_field(&s, c->req_text ? c->req_text : "");
    put(&s, "$", 1);
    snprintf(res, sizeof res, "%d %s", code, msg);
    put_field(&s, res);
    submit(&s);
}
// Ghi nhận lúc kết nối hoặc ngắt kết nối cùng IP và port của client.
void log_conn(const Conn *c, const char *what)
{
    Str s = {0};
    put_time(&s);
    put(&s, "$", 1);
    put_field(&s, c->peer);
    put(&s, "$", 1);
    put_field(&s, what);
    submit(&s);
}
// Định dạng sự kiện cấp server như START hoặc SHUTDOWN theo cú pháp printf.
void log_server(const char *fmt, ...)
{
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);  // Định dạng mà không ghi quá kích thước mảng text.
    va_end(ap);

    Str s = {0};
    put_time(&s);
    put(&s, "$SERVER$", 8);
    put_field(&s, text);
    submit(&s);
}
