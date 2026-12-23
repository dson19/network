#include "protocol.h"

#include <string.h>
// Chọn thông báo mặc định cho mã phản hồi. Chuỗi trả về là hằng, không cần free.
const char *proto_default_msg(int code)
{
    switch (code) {
    case RC_OK:                    return "OK";
    case RC_SYNTAX_ERROR:          return "Syntax error";
    case RC_NOT_LOGGED_IN:         return "Not logged in";
    case RC_ALREADY_LOGGED_IN:     return "Already logged in";
    case RC_INVALID_CREDENTIALS:   return "Wrong username or password";
    case RC_NOT_CAPTAIN:           return "Captain only";
    case RC_TEAM_NOT_FOUND:        return "Team not found";
    case RC_TEAM_NAME_TAKEN:       return "Team name taken";
    case RC_ALREADY_IN_TEAM:       return "Already in a team";
    case RC_TEAM_UNAVAILABLE:      return "Team unavailable";
    case RC_NOT_A_MEMBER:          return "Not a member";
    case RC_REQUEST_NOT_FOUND:     return "Request not found";
    case RC_ALREADY_PENDING:       return "Already pending";
    case RC_CHALLENGE_NOT_FOUND:   return "Challenge not found or not ready";
    case RC_SAME_TEAM:             return "Same team";
    case RC_NOT_IN_MATCH:          return "Not in match";
    case RC_INVALID_TURN:          return "Invalid turn";
    case RC_NOT_ENOUGH_COIN:       return "Not enough coin";
    case RC_CAPACITY_FULL:         return "Capacity full";
    case RC_INVALID_ATTACK:        return "Invalid attack";
    case RC_NO_RESERVE:            return "No reserve";
    case RC_HP_FULL:               return "HP full";
    case RC_INTERNAL_ERROR:        return "Internal error";
    default:                       return "Error";
    }
}
// Kiểm tra tên người dùng chỉ chứa ký tự hợp lệ và độ dài trong giới hạn.
int proto_valid_username(const char *s)
{
    size_t n = strlen(s);
    if (n < USERNAME_MIN || n > USERNAME_MAX)
        return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_';
        if (!ok)
            return 0;
    }
    return 1;
}
// Kiểm tra mật khẩu dài 6–64 byte và chỉ chứa ký tự ASCII in được, trừ khoảng trắng.
int proto_valid_password(const char *s)
{
    size_t n = strlen(s);
    if (n < PASSWORD_MIN || n > PASSWORD_MAX) return 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] < 0x21 || s[i] > 0x7e) return 0;  // Loại khoảng trắng, ký tự điều khiển và byte ngoài ASCII.
    return 1;
}
