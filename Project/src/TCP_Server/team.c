#include "team.h"
#include "match.h"

#include <stdlib.h>
#include <string.h>

typedef struct Pending {
    User *user;
    Team *team;
    struct Pending *next;
} Pending;

typedef struct Challenge {
    Team *from, *to;
    int accepted;
    struct Challenge *next;
} Challenge;

static Team *teams;
static Pending *pending;
static Challenge *challenges;
static int next_team;

cJSON *player(User *u)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "user_id", u->id);
    cJSON_AddStringToObject(o, "username", u->username);
    return o;
}

cJSON *team_identity(User *u)
{
    cJSON *o = player(u);
    if (u->team) cJSON_AddNumberToObject(o, "team_id", u->team->id);
    else cJSON_AddNullToObject(o, "team_id");
    return o;
}

static cJSON *team_info(Team *t)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "team_id", t->id);
    cJSON_AddStringToObject(o, "team_name", t->name);
    return o;
}

static void team_update(Team *t)
{
    cJSON *data = team_info(t);
    cJSON *members = cJSON_AddArrayToObject(data, "members");
    for (int i = 0; i < 3; i++) {
        User *u = t->members[i];
        if (!u) continue;
        cJSON *o = player(u);
        cJSON_AddNumberToObject(o, "slot", i);
        cJSON_AddBoolToObject(o, "is_captain", u == t->captain);
        cJSON_AddBoolToObject(o, "online", u->conn != NULL);
        cJSON_AddItemToArray(members, o);
    }
    for (int i = 0; i < 3; i++) {
        User *u = t->members[i];
        if (u && u->conn) send_event(u->conn, "TEAM_UPDATE", cJSON_Duplicate(data, 1));
    }
    cJSON_Delete(data);
}

static void clear_pending(User *u, Team *t)
{
    Pending **link = &pending;
    while (*link) {
        Pending *p = *link;
        if (p->user == u || p->team == t) {
            *link = p->next;
            free(p);
        } else link = &p->next;
    }
}

static void cancel(Challenge **link)
{
    Challenge *ch = *link;
    *link = ch->next;
    if (ch->from->captain->conn)
        send_event(ch->from->captain->conn, "CHALLENGE_CANCELLED", team_info(ch->to));
    if (ch->to->captain->conn)
        send_event(ch->to->captain->conn, "CHALLENGE_CANCELLED", team_info(ch->from));
    free(ch);
}

static void cancel_all(Team *t)
{
    Challenge **link = &challenges;
    while (*link) {
        if ((*link)->from == t || (*link)->to == t) cancel(link);
        else link = &(*link)->next;
    }
}

static void join(User *u, Team *t)
{
    cancel_all(t);
    u->team = t;
    int i = 0;
    while (t->members[i]) i++;
    t->members[i] = u;
    t->size++;
    clear_pending(u, t->size == 3 ? t : NULL);
    team_update(t);
}

/* Gỡ u khỏi đội t, giữ nguyên số slot của những người còn lại. */
static void drop_member(Team *t, User *u)
{
    for (int i = 0; i < 3; i++)
        if (t->members[i] == u) t->members[i] = NULL;
    u->team = NULL;
    t->size--;
}

static void free_team(Team *t)
{
    clear_pending(NULL, t);
    Team **link = &teams;
    while (*link != t) link = &(*link)->next;
    *link = t->next;
    free(t);
}

/*
 * Sau khi có người rời đội (đăng xuất, bị xóa, hết trận): hủy thách đấu vì thành viên đổi,
 * chọn đội trưởng mới là người có slot nhỏ nhất nếu cần, xóa đội rỗng, báo đội hình.
 */
static void settle(Team *t)
{
    cancel_all(t);
    User *first = NULL;
    for (int i = 0; i < 3 && !first; i++) first = t->members[i];
    if (!first) {
        free_team(t);
        return;
    }
    if (t->captain->team != t) t->captain = first;
    team_update(t);
}

/* Sau trận hoặc khi rời phiên ngoài trận: người offline rời đội. */
void team_cleanup(Team *t)
{
    for (int i = 0; i < 3; i++) {
        User *u = t->members[i];
        if (u && !u->conn) drop_member(t, u);
    }
    settle(t);
}

void team_online(User *u, int replaced)
{
    (void)replaced;
    if (!u->team) return;
    if (u->team->match) match_presence(u, replaced);
    else team_update(u->team);
}

void team_offline(User *u)
{
    clear_pending(u, NULL);
    if (!u->team) return;
    if (u->team->match) match_presence(u, 0);
    else team_cleanup(u->team);
}

void team_clear(void)
{
    match_clear();
    while (teams) team_cleanup(teams);
}

static int create_team(Conn *c, const char *name)
{
    if (!name || !*name) return 2000;
    int count = 0;
    for (const unsigned char *s = (const unsigned char *)name; *s; s++) {
        if (*s < 32) return 2000;
        if ((*s & 0xc0) != 0x80 && ++count > 30) return 2000;
    }
    if (c->user->team) return 5004;
    for (Team *t = teams; t; t = t->next)
        if (!strcmp(t->name, name)) return 5002;
    Team *t = calloc(1, sizeof *t);
    if (!t) return 9001;
    for (int i = 0; name[i]; i++) t->name[i] = name[i];
    t->id = ++next_team;
    t->captain = c->user;
    t->next = teams;
    teams = t;
    respond(c, RC_OK, NULL, team_info(t));
    join(c->user, t);
    return 0;
}

static int lists(Conn *c, const char *cmd)
{
    User *u = c->user;
    Team *mine = u->team;
    cJSON *data = cJSON_CreateObject();
    if (!strcmp(cmd, "TEAM_LIST")) {
        cJSON *a = cJSON_AddArrayToObject(data, "teams");
        for (Team *t = teams; t; t = t->next) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "team_id", t->id);
            cJSON_AddStringToObject(o, "name", t->name);
            cJSON_AddItemToObject(o, "captain", player(t->captain));
            cJSON_AddNumberToObject(o, "size", t->size);
            cJSON_AddStringToObject(o, "state", t->match ? "IN_MATCH" : "IDLE");
            cJSON_AddItemToArray(a, o);
        }
    } else if (!mine || mine->captain != u) {
        cJSON_Delete(data);
        return 4002;
    } else if (!strcmp(cmd, "TEAM_JOIN_LIST")) {
        cJSON *a = cJSON_AddArrayToObject(data, "requests");
        for (Pending *p = pending; p; p = p->next)
            if (p->team == mine) cJSON_AddItemToArray(a, player(p->user));
    } else {
        cJSON *in = cJSON_AddArrayToObject(data, "incoming");
        cJSON *out = cJSON_AddArrayToObject(data, "outgoing");
        for (Challenge *ch = challenges; ch; ch = ch->next) {
            if (ch->from != mine && ch->to != mine) continue;
            int sent = ch->from == mine;
            cJSON *o = team_info(sent ? ch->to : ch->from);
            cJSON_AddBoolToObject(o, "accepted", ch->accepted);
            cJSON_AddItemToArray(sent ? out : in, o);
        }
    }
    respond(c, RC_OK, NULL, data);
    return 0;
}

static int join_request(Conn *c, Team *t)
{
    User *u = c->user;
    if (!t) return 5001;
    if (u->team) return 5004;
    if (t->match || t->size == 3) return 5006;
    for (Pending *p = pending; p; p = p->next)
        if (p->user == u && p->team == t) return 5010;
    Pending *p = malloc(sizeof *p);
    if (!p) return 9001;
    *p = (Pending){u, t, pending};
    pending = p;
    respond(c, RC_OK, NULL, NULL);
    send_event(t->captain->conn, "JOIN_REQUEST", player(u));
    return 0;
}

static int join_reply(Conn *c, Team *t, int user_id, int accept)
{
    Pending **link = &pending;
    while (*link && ((*link)->team != t || (*link)->user->id != user_id))
        link = &(*link)->next;
    Pending *p = *link;
    if (!p) return 5009;
    User *u = p->user;
    *link = p->next;
    free(p);
    respond(c, RC_OK, NULL, NULL);
    cJSON *o = team_info(t);
    cJSON_AddBoolToObject(o, "accepted", accept);
    send_event(u->conn, "JOIN_RESULT", o);
    if (accept) join(u, t);
    return 0;
}

static int kick(Conn *c, Team *t, int user_id)
{
    User *u = NULL;
    for (int i = 0; i < 3; i++)
        if (t->members[i] && t->members[i]->id == user_id) u = t->members[i];
    if (!u || u == c->user) return 5008;
    respond(c, RC_OK, NULL, NULL);
    drop_member(t, u);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "team_id", t->id);
    cJSON_AddItemToObject(o, "by", player(c->user));
    if (u->conn) send_event(u->conn, "KICKED", o);
    else cJSON_Delete(o);
    settle(t);
    return 0;
}

static int delete_team(Conn *c, Team *t)
{
    respond(c, RC_OK, NULL, NULL);
    cancel_all(t);
    for (int i = 0; i < 3; i++) {
        User *u = t->members[i];
        if (!u) continue;
        u->team = NULL;
        if (u == c->user || !u->conn) continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "team_id", t->id);
        cJSON_AddItemToObject(o, "by", player(c->user));
        send_event(u->conn, "TEAM_DELETED", o);
    }
    free_team(t);
    return 0;
}

static int challenge(Conn *c, Team *mine, Team *other, const char *cmd, int accept)
{
    int sending = !strcmp(cmd, "CHALLENGE_SEND");
    int reply = !strcmp(cmd, "CHALLENGE_REPLY");
    if (!other) return sending ? 5001 : 6002;
    if (mine == other) return sending ? 6003 : 6002;
    if (mine->match || other->match || mine->size != other->size) return 5006;
    Challenge **link = &challenges;
    while (*link && !(((*link)->from == mine && (*link)->to == other) ||
                      ((*link)->to == mine && (*link)->from == other)))
        link = &(*link)->next;
    Challenge *ch = *link;
    if (sending) {
        if (ch) return 5010;
        ch = malloc(sizeof *ch);
        if (!ch) return 9001;
        *ch = (Challenge){mine, other, 0, challenges};
        challenges = ch;
        respond(c, RC_OK, NULL, NULL);
        send_event(other->captain->conn, "CHALLENGE", team_info(mine));
    } else if (!ch || ch->from != (reply ? other : mine)) return 6002;
    else if (reply) {
        if (ch->accepted) return 6002;
        if (accept) ch->accepted = 1;
        else {
            *link = ch->next;
            free(ch);
        }
        respond(c, RC_OK, NULL, NULL);
        cJSON *o = team_info(mine);
        cJSON_AddBoolToObject(o, "accepted", accept);
        send_event(other->captain->conn, "CHALLENGE_RESULT", o);
    } else if (!strcmp(cmd, "CHALLENGE_CANCEL")) {
        respond(c, RC_OK, NULL, NULL);
        cancel(link);
    } else {
        if (!ch->accepted) return 6002;
        int rc = match_start(c, mine, other);
        if (rc) return rc;
        *link = ch->next;
        free(ch);
        cancel_all(mine);
        cancel_all(other);
        clear_pending(NULL, mine);
        clear_pending(NULL, other);
    }
    return 0;
}

static int execute(Conn *c, const cJSON *req)
{
    const char *cmd = cJSON_GetObjectItemCaseSensitive(req, "cmd")->valuestring;
    User *u = c->user;
    Team *t = u->team;
    if (!strcmp(cmd, "WHOAMI")) {
        cJSON *o = team_identity(u);
        cJSON_AddBoolToObject(o, "is_captain", t && t->captain == u);
        cJSON_AddStringToObject(o, "state", t && t->match ? "IN_MATCH" : "IDLE");
        respond(c, RC_OK, NULL, o);
        return 0;
    }
    if (!strcmp(cmd, "TEAM_CREATE"))
        return create_team(c, cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(req, "name")));
    if (!strcmp(cmd, "TEAM_LIST") || !strcmp(cmd, "TEAM_JOIN_LIST") ||
        !strcmp(cmd, "CHALLENGE_LIST")) return lists(c, cmd);
    if (!strcmp(cmd, "TEAM_DELETE")) {
        if (!t || u != t->captain) return 4002;
        return t->match ? 5006 : delete_team(c, t);
    }

    int by_user = !strcmp(cmd, "TEAM_JOIN_REPLY") || !strcmp(cmd, "TEAM_KICK");
    int reply = !strcmp(cmd, "TEAM_JOIN_REPLY") || !strcmp(cmd, "CHALLENGE_REPLY");
    int is_challenge = !strcmp(cmd, "CHALLENGE_SEND") || !strcmp(cmd, "CHALLENGE_REPLY") ||
                       !strcmp(cmd, "CHALLENGE_CANCEL") || !strcmp(cmd, "CHALLENGE_START");
    cJSON *id = cJSON_GetObjectItemCaseSensitive(req, by_user ? "user_id" : "team_id");
    cJSON *answer = cJSON_GetObjectItemCaseSensitive(req, "accept");
    if (!cJSON_IsNumber(id) || id->valuedouble != id->valueint || (reply && !cJSON_IsBool(answer)))
        return 2000;
    if (by_user || is_challenge) {
        if (!t || u != t->captain) return 4002;
        if (t->match) return 5006;
    }
    if (by_user)
        return !strcmp(cmd, "TEAM_KICK") ? kick(c, t, id->valueint)
                                         : join_reply(c, t, id->valueint, cJSON_IsTrue(answer));
    Team *other = teams;
    while (other && other->id != id->valueint) other = other->next;
    if (is_challenge)
        return challenge(c, t, other, cmd, cJSON_IsTrue(answer));
    return join_request(c, other);
}

void cmd_team(Conn *c, const cJSON *req)
{
    match_timers();
    int error = execute(c, req);
    if (error) respond(c, error, NULL, NULL);
}
