#include "match.h"
#include "log.h"
#include "ship.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

/* 2 * slot + side gives A0 B0 A1 B1 A2 B2. */
typedef struct {
    User *user;
    ShipStats st;
    int64_t gone;   /* hạn 120 s khi tàu còn sống mà mất kết nối, 0 nếu online */
} Ship;

typedef struct Match {
    int id, current, turns;
    Team *teams[2];
    Ship ships[6];
    int64_t deadline;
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
            ShipStats *st = &s->st;
            cJSON_AddBoolToObject(o, "alive", st->hp > 0);
            cJSON_AddNumberToObject(o, "hp", st->hp);
            cJSON *armor = cJSON_AddArrayToObject(o, "armor");     /* lớp ngoài trước */
            for (int j = st->layers - 1; j >= 0; j--) {
                cJSON *layer = cJSON_CreateObject();
                cJSON_AddStringToObject(layer, "type", st->armor[j].type == ARMOR_BASIC ? "BASIC" : "ADVANCED");
                cJSON_AddNumberToObject(layer, "amor", st->armor[j].amor);
                cJSON_AddItemToArray(armor, layer);
            }
            cJSON_AddNumberToObject(o, "missiles", st->missiles);
            cJSON *guns = cJSON_AddArrayToObject(o, "guns");
            for (int j = 0; j < SHIP_GUNS; j++) {
                if (!st->gun[j]) {
                    cJSON_AddItemToArray(guns, cJSON_CreateNull());
                    continue;
                }
                cJSON *gun = cJSON_CreateObject();
                cJSON_AddStringToObject(gun, "type", st->gun[j] == GUN_AUTO ? "AUTO" : "LASER");
                if (viewer == t) cJSON_AddNumberToObject(gun, "mag", st->mag[j]);
                cJSON_AddItemToArray(guns, gun);
            }
            if (viewer == t) {
                cJSON_AddNumberToObject(o, "coin", st->coin);
                cJSON_AddNumberToObject(o, "ammo_boxes", st->ammo_boxes);
                cJSON_AddNumberToObject(o, "power_packs", st->power_packs);
            }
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

static cJSON *update_data(User *u, const char *action)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "action", action);
    cJSON_AddItemToObject(o, "player", player(u));
    return o;
}

static void update(Match *m, User *u, const char *action, const char *reason)
{
    cJSON *o = update_data(u, action);
    if (reason) cJSON_AddStringToObject(o, "reason", reason);
    broadcast(m, "MATCH_UPDATE", o);
}

static void next_turn(Match *m)
{
    m->deadline = 0;
    for (int n = 0; n < 6; n++) {
        m->current = (m->current + 1) % 6;
        Ship *s = &m->ships[m->current];
        if (!s->st.hp || !s->user->conn) continue;
        s->st.coin += SHIP_TURN_COIN;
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
        if (u) {
            m->ships[i].user = u;
            ship_init(&m->ships[i].st);
        }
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
        cJSON_AddBoolToObject(p, "survived", s->st.hp > 0);
        cJSON_AddNumberToObject(p, "damage_dealt", s->st.damage_dealt);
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
    int alive = 0;
    for (int i = side; i < 6; i += 2)
        if (m->ships[i].st.hp) alive++;
    return alive;
}

void match_presence(User *u, int replaced)
{
    Match *m = u->team->match;
    for (int i = 0; i < 6; i++)
        if (m->ships[i].user == u)
            m->ships[i].gone = u->conn || !m->ships[i].st.hp ? 0 : millis(CLOCK_MONOTONIC) + 120000;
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
        int64_t limit = 0;
        int ended = 0;
        for (int i = 0; i < 6 && !ended; i++) {
            Ship *s = &m->ships[i];
            if (!s->st.hp) s->gone = 0;     /* đã bị bắn hạ trong lúc offline */
            if (!s->gone) continue;
            if (s->gone > now) {
                if (!limit || s->gone < limit) limit = s->gone;
                continue;
            }
            /* Offline quá 120 s: tàu bị loại, không ai được thưởng coin. */
            s->gone = 0;
            s->st.hp = 0;
            log_server("SHIP_DESTROYED match=%d user=%s reason=DISCONNECTED", m->id, s->user->username);
            update(m, s->user, "SHIP_DESTROYED", "DISCONNECTED");
            if (!remaining(m, i % 2)) {
                finish(m, i % 2, "FORFEIT");
                ended = 1;
            }
        }
        if (ended) continue;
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

/* Số nguyên trong JSON; 0 nếu thiếu hoặc sai kiểu. */
static int int_field(const cJSON *req, const char *key, int *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, key);
    if (!cJSON_IsNumber(v) || v->valuedouble != v->valueint) return 0;
    *out = v->valueint;
    return 1;
}

static int attack(Conn *c, Match *m, Ship *from, int my_turn, const cJSON *req)
{
    int target, missiles = 0, idx[SHIP_GUNS], n = 0, extra = 0;
    const cJSON *indexes = cJSON_GetObjectItemCaseSensitive(req, "indexes");
    if (!int_field(req, "target", &target)) return 2000;
    if (cJSON_GetObjectItemCaseSensitive(req, "missiles") && !int_field(req, "missiles", &missiles))
        return 2000;
    if (indexes && !cJSON_IsArray(indexes)) return 2000;
    for (const cJSON *it = indexes ? indexes->child : NULL; it; it = it->next) {
        if (!cJSON_IsNumber(it) || it->valuedouble != it->valueint) return 2000;
        if (n < SHIP_GUNS) idx[n++] = it->valueint;
        else extra = 1;
    }
    if (!my_turn) return 7002;
    Ship *to = NULL;
    for (int i = 1 - m->current % 2; i < 6; i += 2)
        if (m->ships[i].user && m->ships[i].st.hp && m->ships[i].user->id == target) to = &m->ships[i];
    int damage, armor_lost, hp_lost;
    if (!to || extra) return 7007;
    int rc = ship_fire(&from->st, idx, n, missiles, &damage);
    if (rc) return rc;
    ship_hit(&to->st, damage, &armor_lost, &hp_lost);
    from->st.damage_dealt += armor_lost + hp_lost;
    int destroyed = !to->st.hp;
    if (destroyed) from->st.coin += SHIP_KILL_COIN;

    respond(c, RC_OK, NULL, NULL);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "action", "ATTACK");
    cJSON_AddItemToObject(o, "attacker", player(from->user));
    cJSON_AddItemToObject(o, "target", player(to->user));
    cJSON *list = cJSON_AddArrayToObject(o, "indexes");
    for (int k = 0; k < n; k++) cJSON_AddItemToArray(list, cJSON_CreateNumber(idx[k]));
    cJSON_AddNumberToObject(o, "missiles", missiles);
    cJSON_AddNumberToObject(o, "damage", damage);
    cJSON_AddNumberToObject(o, "armor_lost", armor_lost);
    cJSON_AddNumberToObject(o, "hp_lost", hp_lost);
    cJSON_AddBoolToObject(o, "destroyed", destroyed);
    broadcast(m, "MATCH_UPDATE", o);
    if (destroyed) {
        log_server("SHIP_DESTROYED match=%d attacker=%s target=%s", m->id,
                   from->user->username, to->user->username);
        update(m, to->user, "SHIP_DESTROYED", "ATTACK");
    }
    int side = to - m->ships;
    if (!remaining(m, side % 2)) finish(m, side % 2, "ELIMINATED");
    else next_turn(m);
    return 0;
}

static int match_command(Conn *c, const cJSON *req, const char *cmd)
{
    Team *t = c->user->team;
    Match *m = t ? t->match : NULL;
    if (!m) return 7001;
    if (!strcmp(cmd, "GAME_STATE")) {
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "state", snapshot(m, t));
        respond(c, RC_OK, NULL, data);
        return 0;
    }
    Ship *me = NULL;
    for (int i = 0; i < 6; i++)
        if (m->ships[i].user == c->user) me = &m->ships[i];
    int my_turn = m->deadline && me == &m->ships[m->current];
    int value, healed, rc;
    cJSON *o;

    if (!strcmp(cmd, "ATTACK")) return attack(c, m, me, my_turn, req);
    if (!strcmp(cmd, "BUY")) {
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(req, "item");
        if (!cJSON_IsString(item) || !int_field(req, "qty", &value)) return 2000;
        if (!my_turn) return 7002;
        if ((rc = ship_buy(&me->st, item->valuestring, value))) return rc;
        respond(c, RC_OK, NULL, NULL);
        o = update_data(c->user, "PURCHASE");
        cJSON_AddStringToObject(o, "item", item->valuestring);
        cJSON_AddNumberToObject(o, "qty", value);
        log_server("PURCHASE match=%d user=%s item=%s qty=%d coin=%d", m->id, c->user->username,
                   item->valuestring, value, me->st.coin);
    } else if (!strcmp(cmd, "REPAIR")) {
        if (!int_field(req, "hp", &value) || value < 1) return 2000;
        if (!my_turn) return 7002;
        if ((rc = ship_repair(&me->st, value, &healed))) return rc;
        respond(c, RC_OK, NULL, NULL);
        o = update_data(c->user, "REPAIR");
        cJSON_AddNumberToObject(o, "hp", healed);
    } else {
        if (!int_field(req, "index", &value) || value < 0 || value >= SHIP_GUNS) return 2000;
        if (!me->st.hp) return 7002;
        if ((rc = ship_reload(&me->st, value))) return rc;
        respond(c, RC_OK, NULL, NULL);
        o = update_data(c->user, "RELOAD");
        cJSON_AddNumberToObject(o, "index", value);
    }
    broadcast(m, "MATCH_UPDATE", o);
    return 0;
}

void cmd_match(Conn *c, const cJSON *req)
{
    match_timers();
    const char *cmd = cJSON_GetObjectItemCaseSensitive(req, "cmd")->valuestring;
    int error = match_command(c, req, cmd);
    if (error) respond(c, error, NULL, NULL);
}
