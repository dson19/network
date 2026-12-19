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
    const char *fields[3];   /* ngoài cmd, kể cả trường tùy chọn */
} Command;

static const Command COMMANDS[] = {
    { "REGISTER",          0, cmd_register, { "username", "password" } },
    { "LOGIN",             0, cmd_login, { "username", "password" } },
    { "CHANGE_PASSWORD",   1, cmd_change_password, { "old_password", "new_password" } },
    { "WHOAMI",            1, cmd_team, { NULL } },
    { "TEAM_CREATE",       1, cmd_team, { "name" } },
    { "TEAM_LIST",         1, cmd_list, { NULL } },
    { "TEAM_JOIN_REQUEST", 1, cmd_team, { "team_id" } },
    { "TEAM_JOIN_LIST",    1, cmd_list, { NULL } },
    { "TEAM_JOIN_REPLY",   1, cmd_team, { "user_id", "accept" } },
    { "TEAM_KICK",         1, cmd_team, { "user_id" } },
    { "TEAM_DELETE",       1, cmd_team, { NULL } },
    { "CHALLENGE_SEND",    1, cmd_challenge, { "team_id" } },
    { "CHALLENGE_LIST",    1, cmd_list, { NULL } },
    { "CHALLENGE_REPLY",   1, cmd_challenge, { "team_id", "accept" } },
    { "CHALLENGE_CANCEL",  1, cmd_challenge, { "team_id" } },
    { "CHALLENGE_START",   1, cmd_challenge, { "team_id" } },
    { "GAME_STATE",        1, cmd_match, { NULL } },
    { "BUY",               1, cmd_match, { "item", "qty" } },
    { "REPAIR",            1, cmd_match, { "hp" } },
    { "RELOAD",            1, cmd_match, { "index" } },
    { "ATTACK",            1, cmd_match, { "target", "indexes", "missiles" } },
    { "LOGOUT",            1, cmd_logout, { NULL } },
};

static const Command *find_command(const char *name)
{
    if (!name) return NULL;
    for (size_t i = 0; i < sizeof COMMANDS / sizeof *COMMANDS; i++)
        if (strcmp(COMMANDS[i].name, name) == 0)
            return &COMMANDS[i];
    return NULL;
}

static int allowed_fields(const Command *command, const cJSON *request)
{
    for (const cJSON *field = request->child; field; field = field->next) {
        if (!strcmp(field->string, "cmd")) continue;
        size_t i = 0;
        while (i < 3 && command->fields[i] && strcmp(field->string, command->fields[i])) i++;
        if (i == 3 || !command->fields[i]) return 0;
    }
    return 1;
}

void dispatch_line(Conn *conn, const char *line, size_t len)
{
    free(conn->req_text);
    int integer_syntax;
    cJSON *request = request_parse(line, len, &integer_syntax);
    if (!request) {
        /* Dòng lỗi có thể chứa mật khẩu. */
        conn->req_text = strdup("(invalid JSON)");
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }

    conn->req_text = log_mask_request(line);
    const Command *command = find_command(request_string(request, "cmd"));
    if (command && command->fn == cmd_match) match_timers();
    if (!command)
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
    else if (command->need_login && !conn->user)
        respond(conn, RC_NOT_LOGGED_IN, NULL, NULL);
    else if (!command->need_login && conn->user)
        respond(conn, RC_ALREADY_LOGGED_IN, NULL, NULL);
    else if (command->fn == cmd_match && (!conn->user->team || !conn->user->team->match))
        respond(conn, RC_NOT_IN_MATCH, NULL, NULL);
    else if (!integer_syntax || !allowed_fields(command, request))
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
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
