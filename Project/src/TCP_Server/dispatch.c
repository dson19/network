#include "dispatch.h"

#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "protocol.h"
#include "request.h"
#include "challenge.h"
#include "session.h"
#include "team.h"
#include "match.h"

typedef void (*Handler)(Conn *c, const cJSON *req);

/* need_login = 1: chưa đăng nhập thì trả 3001 trước khi xét tham số. */
typedef struct {
    const char *name;
    int         need_login;
    Handler     fn;
} Command;

static const Command COMMANDS[] = {
    { "REGISTER",          0, cmd_register },
    { "LOGIN",             0, cmd_login },
    { "CHANGE_PASSWORD",   1, cmd_change_password },
    { "WHOAMI",            1, cmd_team },
    { "TEAM_CREATE",       1, cmd_team },
    { "TEAM_LIST",         1, cmd_list },
    { "TEAM_JOIN_REQUEST", 1, cmd_team },
    { "TEAM_JOIN_LIST",    1, cmd_list },
    { "TEAM_JOIN_REPLY",   1, cmd_team },
    { "TEAM_KICK",         1, cmd_team },
    { "TEAM_DELETE",       1, cmd_team },
    { "CHALLENGE_SEND",    1, cmd_challenge },
    { "CHALLENGE_LIST",    1, cmd_list },
    { "CHALLENGE_REPLY",   1, cmd_challenge },
    { "CHALLENGE_CANCEL",  1, cmd_challenge },
    { "CHALLENGE_START",   1, cmd_challenge },
    { "GAME_STATE",        1, cmd_match },
    { "BUY",               1, cmd_match },
    { "REPAIR",            1, cmd_match },
    { "RELOAD",            1, cmd_match },
    { "ATTACK",            1, cmd_match },
    { "LOGOUT",            1, cmd_logout },
};

static const Command *find_command(const char *name)
{
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof COMMANDS / sizeof *COMMANDS; i++)
        if (strcmp(COMMANDS[i].name, name) == 0)
            return &COMMANDS[i];
    return NULL;
}

void dispatch_line(Conn *conn, const char *line, size_t len)
{
    free(conn->req_text);
    cJSON *request = request_parse(line, len);
    if (!request) {
        /* Dòng lỗi có thể chứa mật khẩu. */
        conn->req_text = strdup("(invalid JSON)");
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }

    conn->req_text = log_mask_request(line);
    const Command *command = find_command(request_string(request, "cmd"));
    if (!command)
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
    else if (command->need_login && !conn->user)
        respond(conn, RC_NOT_LOGGED_IN, NULL, NULL);
    else
        command->fn(conn, request);
    cJSON_Delete(request);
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
