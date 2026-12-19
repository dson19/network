#include "request.h"

#include <ctype.h>
#include <string.h>

/* cJSON kiểm tra cấu trúc nhưng chấp nhận một số dạng số ngoài chuẩn JSON. */
static const char *number_end(const char *p)
{
    if (*p == '-') p++;
    if (*p == '0') {
        p++;
    } else {
        if (!isdigit((unsigned char)*p)) return NULL;
        while (isdigit((unsigned char)*p)) p++;
    }
    if (*p == '.') {
        p++;
        if (!isdigit((unsigned char)*p)) return NULL;
        while (isdigit((unsigned char)*p)) p++;
    }
    if (*p == 'e' || *p == 'E') {
        p++;
        if (*p == '-' || *p == '+') p++;
        if (!isdigit((unsigned char)*p)) return NULL;
        while (isdigit((unsigned char)*p)) p++;
    }
    return !*p || strchr(" \t\r,]}", *p) ? p : NULL;
}

/* linebuf kết thúc dòng bằng NUL. cJSON không biểu diễn được NUL trong chuỗi. */
static int valid_tokens(const char *p, int *integer_syntax)
{
    int in_string = 0;
    while (*p) {
        if (*p == '"') {
            in_string = !in_string;
        } else if (in_string && *p == '\\') {
            p++;
            if (!*p) return 0;
            if (*p == 'u') {
                if (strncmp(p + 1, "0000", 4) == 0) return 0;
                for (int i = 0; i < 4; i++) {
                    p++;
                    if (!isxdigit((unsigned char)*p)) return 0;
                }
            }
        } else if ((unsigned char)*p < 0x20) {
            if (in_string || (*p != '\t' && *p != '\r')) return 0;
        } else if (!in_string && (*p == '-' || isdigit((unsigned char)*p))) {
            const char *end = number_end(p);
            if (!end) return 0;
            /* Số JSON hợp lệ vẫn có thể sai kiểu số nguyên của giao thức. */
            if (strspn(p, "-0123456789") != (size_t)(end - p)) *integer_syntax = 0;
            p = end;
            continue;
        }
        p++;
    }
    return !in_string;
}

static int valid_utf8(const char *text, size_t len)
{
    const unsigned char *bytes = (const unsigned char *)text;
    for (size_t i = 0; i < len; ) {
        unsigned char first = bytes[i++];
        if (first == 0)
            return 0;
        if (first < 0x80)
            continue;
        if (first < 0xc2 || first > 0xf4)
            return 0;
        size_t tails = first < 0xe0 ? 1 : (first < 0xf0 ? 2 : 3);
        if (tails > len - i)
            return 0;
        unsigned char second = bytes[i];
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90))
            return 0;
        for (size_t tail = 0; tail < tails; tail++)
            if ((bytes[i++] & 0xc0) != 0x80)
                return 0;
    }
    return 1;
}

static int duplicate_keys(const cJSON *item)
{
    for (const cJSON *a = item->child; a; a = a->next) {
        if (a->string) {
            for (const cJSON *b = a->next; b; b = b->next)
                if (!strcmp(a->string, b->string)) return 1;
        }
        if (a->child && duplicate_keys(a)) return 1;
    }
    return 0;
}

cJSON *request_parse(const char *line, size_t len, int *integer_syntax)
{
    *integer_syntax = 1;
    const char *end = line;
    cJSON *req = NULL;
    if (len && valid_utf8(line, len) && valid_tokens(line, integer_syntax))
        req = cJSON_ParseWithLengthOpts(line, len, &end, 0);
    while (end < line + len && (*end == ' ' || *end == '\t' || *end == '\r'))
        end++;
    if (!cJSON_IsObject(req) || end != line + len || duplicate_keys(req)) {
        cJSON_Delete(req);
        return NULL;
    }
    return req;
}

const char *request_string(const cJSON *request, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(request, key));
}

int request_int(const cJSON *request, const char *key, int *value)
{
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(request, key);
    if (!cJSON_IsNumber(field) || field->valuedouble != field->valueint)
        return 0;
    *value = field->valueint;
    return 1;
}
