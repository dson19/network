#ifndef PROTOCOL_H
#define PROTOCOL_H

/* Giới hạn tính cả dấu kết thúc CRLF. */
#define MAX_LINE_BYTES 8192      /* 1 message, tính cả \r\n */

#define USERNAME_MIN 3
#define USERNAME_MAX 20
#define PASSWORD_MIN 6
#define PASSWORD_MAX 64

/* Mã kết quả theo mục Giao thức trong report. */
enum {
    RC_OK                 = 1000,

    RC_SYNTAX_ERROR       = 2000,

    RC_NOT_LOGGED_IN      = 3001,
    RC_ALREADY_LOGGED_IN  = 3002,
    RC_WRONG_CREDENTIALS  = 3003,

    RC_INTERNAL_ERROR      = 9001
};

/* msg mặc định của từng mã; "Error" nếu mã chưa có trong bảng. */
const char *proto_default_msg(int code);

/* 3-20 ký tự a-z A-Z 0-9 _ */
int proto_valid_username(const char *s);

/* 6-64 byte */
int proto_valid_password(const char *s);

#endif
