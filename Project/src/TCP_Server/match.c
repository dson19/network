#include "match.h"
#include "log.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

/* 2 * slot + side gives A0 B0 A1 B1 A2 B2. */
typedef struct {
    User *user;
    int hp, rounds, damage;
} Ship;

typedef struct Match {
    int id, current, turns;
    Team *teams[2];
    Ship ships[6];
    int64_t deadline, offline[2];
    struct Match *next;
} Match;

static Match *matches;
static int next_match;

static int64_t millis(clockid_t clock)
{
    struct timespec t;
    clock_gettime(clock, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int64_t wall_deadline(Match *m)
{
    return millis(CLOCK_REALTIME) + m->deadline - millis(CLOCK_MONOTONIC);
}

static cJSON *snapshot(Match *m, Team *viewer)
{
    cJSON *state = cJSON_CreateObject();
    cJSON_AddNumberToObject(state, "match_id", m->id);
    cJSON_AddNullToObject(state, "chest");
    if (m->deadline) {
        cJSON *turn = cJSON_AddObjectToObject(state, "turn");
        cJSON_AddItemToObject(turn, "player", player(m->ships[m->current].user));
        cJSON_AddNumberToObject(turn, "deadline_ms", wall_deadline(m));
    } else cJSON_AddNullToObject(state, "turn");
    cJSON *teams = cJSON_AddArrayToObject(state, "teams");
    for (int side = 0; side < 2; side++) {
        Team *t = m->teams[side];
        cJSON *team = cJSON_CreateObject();
        cJSON_AddItemToArray(teams, team);
        cJSON_AddNumberToObject(team, "team_id", t->id);
        cJSON_AddStringToObject(team, "name", t->name);
        cJSON *ships = cJSON_AddArrayToObject(team, "ships");
        for (int i = side; i < 6; i += 2) {
            Ship *s = &m->ships[i];
            if (!s->user) continue;
            cJSON *o = player(s->user);
            cJSON_AddItemToArray(ships, o);
            cJSON_AddNumberToObject(o, "slot", i / 2);
            cJSON_AddBoolToObject(o, "online", s->user->conn != NULL);
            cJSON_AddBoolToObject(o, "alive", s->hp > 0);
            cJSON_AddNumberToObject(o, "hp", s->hp);
            cJSON *guns = cJSON_AddArrayToObject(o, "guns");
            cJSON *gun = cJSON_CreateObject();
            cJSON_AddStringToObject(gun, "type", "AUTO");
            if (viewer == t) cJSON_AddNumberToObject(gun, "mag", s->rounds);
            cJSON_AddItemToArray(guns, gun);
            for (int j = 1; j < 4; j++) cJSON_AddItemToArray(guns, cJSON_CreateNull());
        }
    }
    return state;
}

static void broadcast(Match *m, const char *event, cJSON *data)
{
    for (int side = 0; side < 2; side++) {
        cJSON *copy = cJSON_Duplicate(data, 1);
        cJSON_AddItemToObject(copy, "state", snapshot(m, m->teams[side]));
        for (int i = side; i < 6; i += 2) {
            User *u = m->ships[i].user;
            if (u && u->conn) send_event(u->conn, event, cJSON_Duplicate(copy, 1));
        }
        cJSON_Delete(copy);
    }
    cJSON_Delete(data);
}

static void update(Match *m, User *u, const char *action, const char *reason)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "action", action);
    cJSON_AddItemToObject(o, "player", player(u));
    if (reason) cJSON_AddStringToObject(o, "reason", reason);
    broadcast(m, "MATCH_UPDATE", o);
}

static void next_turn(Match *m)
{
    m->deadline = 0;
    for (int n = 0; n < 6; n++) {
        m->current = (m->current + 1) % 6;
        Ship *s = &m->ships[m->current];
        if (!s->hp || !s->user->conn) continue;
        m->deadline = millis(CLOCK_MONOTONIC) + 30000;
        m->turns++;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddItemToObject(o, "player", player(s->user));
        cJSON_AddNumberToObject(o, "deadline_ms", wall_deadline(m));
        broadcast(m, "TURN_START", o);
        return;
    }
}

int match_start(Conn *c, Team *a, Team *b)
{
    Match *m = calloc(1, sizeof *m);
    if (!m) return 9001;
    m->next = matches;
    matches = m;
    m->id = ++next_match;
    m->teams[0] = a;
    m->teams[1] = b;
    a->match = b->match = m;
    for (int i = 0; i < 6; i++) {
        User *u = m->teams[i % 2]->members[i / 2];
        if (u) m->ships[i] = (Ship){u, 1000, 50, 0};
    }
    respond(c, RC_OK, NULL, NULL);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "match_id", m->id);
    broadcast(m, "MATCH_START", o);
    m->current = -1;
    next_turn(m);
    return 0;
}

static void finish(Match *m, int loser, const char *reason)
{
    m->deadline = 0;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "winner_team_id", m->teams[1-loser]->id);
    cJSON_AddNumberToObject(o, "loser_team_id", m->teams[loser]->id);
    cJSON_AddStringToObject(o, "reason", reason);
    cJSON_AddNumberToObject(o, "turns", m->turns);
    cJSON *stats = cJSON_AddArrayToObject(o, "stats");
    for (int i = 0; i < 6; i++) {
        Ship *s = &m->ships[i];
        if (!s->user) continue;
        cJSON *p = player(s->user);
        cJSON_AddNumberToObject(p, "team_id", s->user->team->id);
        cJSON_AddBoolToObject(p, "survived", s->hp > 0);
        cJSON_AddNumberToObject(p, "damage_dealt", s->damage);
        cJSON_AddItemToArray(stats, p);
    }
    broadcast(m, "MATCH_END", o);
    log_server("MATCH_END id=%d winner=%d reason=%s", m->id, m->teams[1-loser]->id, reason);
    Match **link = &matches;
    while (*link != m) link = &(*link)->next;
    *link = m->next;
    for (int side = 0; side < 2; side++) {
        m->teams[side]->match = NULL;
        team_cleanup(m->teams[side]);
    }
    free(m);
}

static int remaining(Match *m, int side)
{
    int alive = 0, connected = 0;
    for (int i = side; i < 6; i += 2) {
        if (m->ships[i].hp) {
            alive++;
            if (m->ships[i].user->conn) connected++;
        }
    }
    if (connected) m->offline[side] = 0;
    else if (!m->offline[side]) m->offline[side] = millis(CLOCK_MONOTONIC) + 120000;
    return alive;
}

void match_presence(User *u, int replaced)
{
    Match *m = u->team->match;
    remaining(m, u->team == m->teams[1]);
    if (u->conn) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "match_id", m->id);
        cJSON_AddItemToObject(o, "state", snapshot(m, u->team));
        send_event(u->conn, "MATCH_RESUME", o);
        if (!replaced) update(m, u, "RECONNECTED", NULL);
        if (!m->deadline) next_turn(m);
    } else {
        update(m, u, "DISCONNECTED", NULL);
        if (m->deadline && m->ships[m->current].user == u) {
            update(m, u, "TURN_SKIPPED", "DISCONNECTED");
            next_turn(m);
        }
    }
}

/* Hết hạn trước khi xử lý yêu cầu. Trả timeout cho poll. */
int match_timers(void)
{
    int64_t now = millis(CLOCK_MONOTONIC), nearest = 0;
    for (Match *m = matches, *next; m; m = next) {
        next = m->next;
        int side = !m->offline[0] || (m->offline[1] && m->offline[1] < m->offline[0]);
        int64_t limit = m->offline[side];
        if (limit && limit <= now) {
            finish(m, side, "FORFEIT");
            continue;
        }
        if (m->deadline && m->deadline <= now) {
            update(m, m->ships[m->current].user, "TURN_SKIPPED", "TIMEOUT");
            next_turn(m);
        }
        if (m->deadline && (!limit || m->deadline < limit)) limit = m->deadline;
        if (limit && (!nearest || limit < nearest)) nearest = limit;
    }
    return nearest ? (int)(nearest - now) : -1;
}

void match_clear(void)
{
    while (matches) {
        Match *m = matches;
        matches = m->next;
        free(m);
    }
}

static int match_command(Conn *c, const cJSON *req, int attack)
{
    Team *t = c->user->team;
    Match *m = t ? t->match : NULL;
    if (!m) return 7001;
    if (!attack) {
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "state", snapshot(m, t));
        respond(c, RC_OK, NULL, data);
        return 0;
    }
    cJSON *target = cJSON_GetObjectItemCaseSensitive(req, "target");
    cJSON *indexes = cJSON_GetObjectItemCaseSensitive(req, "indexes");
    cJSON *missiles = cJSON_GetObjectItemCaseSensitive(req, "missiles");
    if (!cJSON_IsNumber(target) || target->valuedouble != target->valueint ||
        !cJSON_IsNumber(missiles) || missiles->valuedouble != missiles->valueint ||
        !cJSON_IsArray(indexes)) return 2000;
    Ship *from = &m->ships[m->current];
    if (!m->deadline || from->user != c->user) return 7002;
    int enemy = 1 - m->current % 2;
    Ship *to = NULL;
    for (int i = enemy; i < 6; i += 2)
        if (m->ships[i].hp && m->ships[i].user->id == target->valueint) to = &m->ships[i];
    cJSON *gun = cJSON_GetArrayItem(indexes, 0);
    if (!to || missiles->valueint || cJSON_GetArraySize(indexes) != 1 ||
        !cJSON_IsNumber(gun) || gun->valuedouble != 0 || !from->rounds) return 7007;
    respond(c, RC_OK, NULL, NULL);
    from->rounds--;
    from->damage += 100;
    to->hp -= 100;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "action", "ATTACK");
    cJSON_AddItemToObject(o, "attacker", player(from->user));
    cJSON_AddItemToObject(o, "target", player(to->user));
    cJSON_AddItemToObject(o, "indexes", cJSON_Duplicate(indexes, 1));
    cJSON_AddNumberToObject(o, "missiles", 0);
    cJSON_AddNumberToObject(o, "damage", 100);
    cJSON_AddNumberToObject(o, "armor_lost", 0);
    cJSON_AddNumberToObject(o, "hp_lost", 100);
    cJSON_AddBoolToObject(o, "destroyed", !to->hp);
    broadcast(m, "MATCH_UPDATE", o);
    if (!to->hp) update(m, to->user, "SHIP_DESTROYED", "ATTACK");
    if (!remaining(m, enemy)) finish(m, enemy, "ELIMINATED");
    else next_turn(m);
    return 0;
}

void cmd_match(Conn *c, const cJSON *req)
{
    match_timers();
    const char *cmd = cJSON_GetObjectItemCaseSensitive(req, "cmd")->valuestring;
    int error = match_command(c, req, !strcmp(cmd, "ATTACK"));
    if (error) respond(c, error, NULL, NULL);
}
