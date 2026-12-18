#ifndef REQUEST_H
#define REQUEST_H

#include <stddef.h>
#include "cJSON.h"

/* linebuf đã tách CRLF và thêm NUL. Bên gọi giải phóng kết quả bằng cJSON_Delete. */
cJSON *request_parse(const char *line, size_t len, int *integer_syntax);
const char *request_string(const cJSON *request, const char *key);
int request_int(const cJSON *request, const char *key, int *value);

#endif
