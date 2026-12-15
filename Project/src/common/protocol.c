#include "protocol.h"

#include <string.h>

const char *proto_default_msg(int code)
{
    switch (code) {
    case RC_OK:                return "OK";
    case RC_SYNTAX_ERROR:      return "Syntax error";
    case RC_NOT_LOGGED_IN:     return "Not logged in";
    case RC_ALREADY_LOGGED_IN: return "Already logged in";
    case RC_WRONG_CREDENTIALS: return "Wrong username or password";
    case 4002: return "Captain only";
    case 5001: return "Team not found";
    case 5002: return "Team name taken";
    case 5004: return "Already in a team";
    case 5006: return "Team unavailable";
    case 5008: return "Not a member";
    case 5009: return "Request not found";
    case 5010: return "Already pending";
    case 6002: return "Challenge not found or not ready";
    case 6003: return "Same team";
    case 7001: return "Not in match";
    case 7002: return "Invalid turn";
    case 7004: return "Not enough coin";
    case 7005: return "Capacity full";
    case 7007: return "Invalid attack";
    case 7009: return "No reserve";
    case 7010: return "HP full";
    case RC_INTERNAL_ERROR:      return "Internal error";
    default:                   return "Error";
    }
}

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

int proto_valid_password(const char *s)
{
    size_t n = strlen(s);
    return n >= PASSWORD_MIN && n <= PASSWORD_MAX;
}
