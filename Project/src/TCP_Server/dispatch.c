#include "dispatch.h"

#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "protocol.h"
#include "session.h"
#include "team.h"
#include "match.h"

typedef void (*Handler)(Conn *c, const cJSON *req);

/* need_login = 1: chưa đăng nhập thì trả 3001 trước khi xét tham số. */
static const struct {
    const char *name;
    int         need_login;
    Handler     fn;
} COMMANDS[] = {
    { "REGISTER",        0, cmd_register },
    { "LOGIN",           0, cmd_login },
    { "CHANGE_PASSWORD", 1, cmd_change_password },
    { "WHOAMI", 1, cmd_team },
    { "TEAM_CREATE", 1, cmd_team },
    { "TEAM_LIST", 1, cmd_team },
    { "TEAM_JOIN_REQUEST", 1, cmd_team },
    { "TEAM_JOIN_LIST", 1, cmd_team },
    { "TEAM_JOIN_REPLY", 1, cmd_team },
    { "TEAM_KICK", 1, cmd_team },
    { "TEAM_DELETE", 1, cmd_team },
    { "CHALLENGE_SEND", 1, cmd_team },
    { "CHALLENGE_LIST", 1, cmd_team },
    { "CHALLENGE_REPLY", 1, cmd_team },
    { "CHALLENGE_CANCEL", 1, cmd_team },
    { "CHALLENGE_START", 1, cmd_team },
    { "GAME_STATE", 1, cmd_match },
    { "BUY", 1, cmd_match },
    { "REPAIR", 1, cmd_match },
    { "RELOAD", 1, cmd_match },
    { "ATTACK", 1, cmd_match },
    { "LOGOUT",          1, cmd_logout },
};

static void mask_passwords(cJSON *object)
{
    cJSON *it = object->child;
    while (it) {
        cJSON *next = it->next;
        if (it->string && strcasestr(it->string, "password")) {
            cJSON *mask = cJSON_CreateString("***");
            if (mask && (mask->string = strdup(it->string)) != NULL) {
                cJSON_ReplaceItemViaPointer(object, it, mask);
            } else {
                cJSON_Delete(mask);
                cJSON_Delete(cJSON_DetachItemViaPointer(object, it));
            }
        } else if (it->child) {
            mask_passwords(it);
        }
        it = next;
    }
}

static char *masked_text(const cJSON *req)
{
    cJSON *copy = cJSON_Duplicate(req, 1);
    if (!copy)
        return strdup("?");
    mask_passwords(copy);
    char *s = cJSON_PrintUnformatted(copy);
    cJSON_Delete(copy);
    return s ? s : strdup("?");
}

/* cJSON lưu chuỗi kết thúc bằng NUL; không chấp nhận NUL trong JSON đầu vào. */
static int valid_json_text(const char *text, size_t len)
{
    const unsigned char *bytes = (const unsigned char *)text;
    for (size_t i = 0; i < len; ) {
        unsigned char first = bytes[i++];
        if (first == 0)
            return 0;
        if (first == '\\' && i < len) {
            if (bytes[i] == '\\')
                i++;
            else if (len - i >= 5 && memcmp(bytes + i, "u0000", 5) == 0)
                return 0;
        }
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

void dispatch_line(Conn *c, const char *line, size_t len)
{
    free(c->req_text);
    c->req_text = NULL;

    const char *end = line;
    cJSON *req = valid_json_text(line, len) ? cJSON_ParseWithLengthOpts(line, len, &end, 0) : NULL;
    while (end < line + len && (*end == ' ' || *end == '\t' || *end == '\r'))
        end++;
    if (!cJSON_IsObject(req) || end != line + len) {
        /* Không ghi nguyên dòng vào log vì có thể chứa mật khẩu. */
        c->req_text = strdup("(invalid JSON)");
        respond(c, RC_SYNTAX_ERROR, NULL, NULL);
        cJSON_Delete(req);
        return;
    }
    c->req_text = masked_text(req);

    const cJSON *cmd = cJSON_GetObjectItemCaseSensitive(req, "cmd");
    const char *name = cJSON_IsString(cmd) ? cmd->valuestring : NULL;
    size_t found = sizeof COMMANDS / sizeof *COMMANDS;
    for (size_t i = 0; name && i < sizeof COMMANDS / sizeof *COMMANDS; i++)
        if (strcmp(COMMANDS[i].name, name) == 0)
            found = i;

    if (found == sizeof COMMANDS / sizeof *COMMANDS) {
        respond(c, RC_SYNTAX_ERROR, NULL, NULL);
    } else {
        if (COMMANDS[found].need_login && c->user == NULL)
            respond(c, RC_NOT_LOGGED_IN, NULL, NULL);
        else
            COMMANDS[found].fn(c, req);
    }
    cJSON_Delete(req);
}

void respond(Conn *c, int code, const char *msg, cJSON *data)
{
    if (!msg)
        msg = proto_default_msg(code);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "res");
    cJSON_AddNumberToObject(o, "code", code);
    cJSON_AddStringToObject(o, "msg", msg);
    if (data && code == RC_OK)
        cJSON_AddItemToObject(o, "data", data);
    else
        cJSON_Delete(data);

    char *s = cJSON_PrintUnformatted(o);
    if (s && strlen(s) <= MAX_LINE_BYTES - 2) {
        conn_send_line(c, s);
    } else {
        code = RC_INTERNAL_ERROR;
        msg = proto_default_msg(code);
        conn_send_line(c, "{\"type\":\"res\",\"code\":9001,\"msg\":\"Internal error\"}");
    }
    log_request(c, code, msg);
    free(s);
    cJSON_Delete(o);
    free(c->req_text);
    c->req_text = NULL;
}

void send_event(Conn *c, const char *evt, cJSON *data)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "evt");
    cJSON_AddStringToObject(o, "evt", evt);
    cJSON_AddItemToObject(o, "data", data ? data : cJSON_CreateObject());
    char *s = cJSON_PrintUnformatted(o);
    if (s && strlen(s) <= MAX_LINE_BYTES - 2)
        conn_send_line(c, s);
    else
        log_server("EVENT_NOT_SENT name=%s", evt);
    free(s);
    cJSON_Delete(o);
}
