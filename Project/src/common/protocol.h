#ifndef PROTOCOL_H
#define PROTOCOL_H

/* Giới hạn tính cả dấu kết thúc CRLF. */
#define MAX_LINE_BYTES 65536      /* 1 message, tính cả \r\n */

#define USERNAME_MIN 3
#define USERNAME_MAX 20
#define PASSWORD_MIN 6
#define PASSWORD_MAX 64

/* Mã kết quả theo mục Giao thức trong report. */
enum {
    RC_OK                   = 1000,

    RC_SYNTAX_ERROR         = 2000,

    RC_NOT_LOGGED_IN        = 3001,
    RC_ALREADY_LOGGED_IN    = 3002,
    RC_INVALID_CREDENTIALS  = 3003,

    RC_NOT_CAPTAIN          = 4002,

    RC_TEAM_NOT_FOUND       = 5001,
    RC_TEAM_NAME_TAKEN      = 5002,
    RC_ALREADY_IN_TEAM      = 5004,
    RC_TEAM_UNAVAILABLE     = 5006,
    RC_NOT_A_MEMBER         = 5008,
    RC_REQUEST_NOT_FOUND    = 5009,
    RC_ALREADY_PENDING      = 5010,

    RC_CHALLENGE_NOT_FOUND  = 6002,
    RC_SAME_TEAM            = 6003,

    RC_NOT_IN_MATCH         = 7001,
    RC_INVALID_TURN         = 7002,
    RC_NOT_ENOUGH_COIN      = 7004,
    RC_CAPACITY_FULL        = 7005,
    RC_INVALID_ATTACK       = 7007,
    RC_NO_RESERVE           = 7009,
    RC_HP_FULL              = 7010,

    RC_INTERNAL_ERROR       = 9001,
};

/* msg mặc định của từng mã; "Error" nếu mã chưa có trong bảng. */
const char *proto_default_msg(int code);

/* 3-20 ký tự a-z A-Z 0-9 _ */
int proto_valid_username(const char *s);

/* 6-64 ký tự ASCII 0x21–0x7E */
int proto_valid_password(const char *s);

#endif
