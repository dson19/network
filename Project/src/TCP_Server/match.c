#include "match.h"
#include "log.h"
#include "request.h"
#include "ship.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TURN_TIMEOUT_MS 30000
#define OFFLINE_TIMEOUT_MS 120000
#define MATCH_CAPACITY (2 * TEAM_CAPACITY)

/* Chỉ số 2 * slot + side cho thứ tự A0, B0, A1, B1, A2, B2. */
typedef struct {
    User *user;
    ShipStats stats;
    int64_t offline_deadline;   /* hạn 120 s khi tàu còn sống mà mất kết nối, 0 nếu online */
} Ship;

typedef struct Match {
    int id, current, turns;
    Team *teams[2];
    Ship ships[MATCH_CAPACITY];
    int64_t deadline;
    struct Match *next;
} Match;

static Match *matches;
static int next_match_id;

static int64_t millis(clockid_t clock)
{
    struct timespec t;
    clock_gettime(clock, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int64_t wall_deadline(Match *match)
{
    return millis(CLOCK_REALTIME) + match->deadline - millis(CLOCK_MONOTONIC);
}

static cJSON *ship_snapshot(const Ship *ship, int slot, int same_team)
{
    cJSON *data = player(ship->user);
    cJSON_AddNumberToObject(data, "slot", slot);
    cJSON_AddBoolToObject(data, "online", ship->user->conn != NULL);
    const ShipStats *stats = &ship->stats;
    cJSON_AddBoolToObject(data, "alive", stats->hp > 0);
    cJSON_AddNumberToObject(data, "hp", stats->hp);
    cJSON *armor = cJSON_AddArrayToObject(data, "armor");     /* lớp ngoài trước */
    for (int j = stats->layers - 1; j >= 0; j--) {
        cJSON *layer = cJSON_CreateObject();
        cJSON_AddStringToObject(layer, "type", stats->armor[j].type == ARMOR_BASIC ? "BASIC" : "ADVANCED");
        cJSON_AddNumberToObject(layer, "amor", stats->armor[j].amor);
        cJSON_AddItemToArray(armor, layer);
    }
    cJSON_AddNumberToObject(data, "missiles", stats->missiles);
    cJSON *guns = cJSON_AddArrayToObject(data, "guns");
    for (int j = 0; j < SHIP_GUNS; j++) {
        if (!stats->gun[j]) {
            cJSON_AddItemToArray(guns, cJSON_CreateNull());
            continue;
        }
        cJSON *gun = cJSON_CreateObject();
        cJSON_AddStringToObject(gun, "type", stats->gun[j] == GUN_AUTO ? "AUTO" : "LASER");
        if (same_team) cJSON_AddNumberToObject(gun, "mag", stats->mag[j]);
        cJSON_AddItemToArray(guns, gun);
    }
    if (same_team) {
        cJSON_AddNumberToObject(data, "coin", stats->coin);
        cJSON_AddNumberToObject(data, "ammo_boxes", stats->ammo_boxes);
        cJSON_AddNumberToObject(data, "power_packs", stats->power_packs);
    }
    return data;
}

static cJSON *match_snapshot(Match *match, Team *viewer)
{
    cJSON *state = cJSON_CreateObject();
    cJSON_AddNumberToObject(state, "match_id", match->id);
    if (match->deadline) {
        cJSON *turn = cJSON_AddObjectToObject(state, "turn");
        cJSON_AddItemToObject(turn, "player", player(match->ships[match->current].user));
        cJSON_AddNumberToObject(turn, "deadline_ms", wall_deadline(match));
    } else cJSON_AddNullToObject(state, "turn");
    cJSON *teams = cJSON_AddArrayToObject(state, "teams");
    for (int side = 0; side < 2; side++) {
        Team *side_team = match->teams[side];
        cJSON *team = cJSON_CreateObject();
        cJSON_AddItemToArray(teams, team);
        cJSON_AddNumberToObject(team, "team_id", side_team->id);
        cJSON_AddStringToObject(team, "name", side_team->name);
        cJSON *ships = cJSON_AddArrayToObject(team, "ships");
        for (int i = side; i < MATCH_CAPACITY; i += 2) {
            Ship *ship = &match->ships[i];
            if (!ship->user) continue;
            cJSON_AddItemToArray(ships, ship_snapshot(ship, i / 2, viewer == side_team));
        }
    }
    return state;
}

static void broadcast(Match *match, const char *event, cJSON *data)
{
    for (int side = 0; side < 2; side++) {
        cJSON *copy = cJSON_Duplicate(data, 1);
        cJSON_AddItemToObject(copy, "state", match_snapshot(match, match->teams[side]));
        for (int i = side; i < MATCH_CAPACITY; i += 2) {
            User *user = match->ships[i].user;
            if (user && user->conn) send_event(user->conn, event, cJSON_Duplicate(copy, 1));
        }
        cJSON_Delete(copy);
    }
    cJSON_Delete(data);
}

static cJSON *update_data(User *user, const char *action)
{
    cJSON *event_data = cJSON_CreateObject();
    cJSON_AddStringToObject(event_data, "action", action);
    cJSON_AddItemToObject(event_data, "player", player(user));
    return event_data;
}

static void update(Match *match, User *user, const char *action, const char *reason)
{
    cJSON *event_data = update_data(user, action);
    if (reason) cJSON_AddStringToObject(event_data, "reason", reason);
    broadcast(match, "MATCH_UPDATE", event_data);
}

static void next_turn(Match *match)
{
    match->deadline = 0;
    for (int n = 0; n < MATCH_CAPACITY; n++) {
        match->current = (match->current + 1) % MATCH_CAPACITY;
        Ship *ship = &match->ships[match->current];
        if (!ship->stats.hp || !ship->user->conn) continue;
        ship->stats.coin += SHIP_TURN_COIN;
        match->deadline = millis(CLOCK_MONOTONIC) + TURN_TIMEOUT_MS;
        match->turns++;
        cJSON *event_data = cJSON_CreateObject();
        cJSON_AddItemToObject(event_data, "player", player(ship->user));
        cJSON_AddNumberToObject(event_data, "deadline_ms", wall_deadline(match));
        broadcast(match, "TURN_START", event_data);
        return;
    }
}

int match_create(Team *a, Team *b)
{
    Match *match = calloc(1, sizeof *match);
    if (!match) return RC_INTERNAL_ERROR;
    match->next = matches;
    matches = match;
    match->id = ++next_match_id;
    match->teams[0] = a;
    match->teams[1] = b;
    a->match = b->match = match;
    for (int i = 0; i < MATCH_CAPACITY; i++) {
        User *user = match->teams[i % 2]->members[i / 2];
        if (user) {
            match->ships[i].user = user;
            ship_init(&match->ships[i].stats);
        }
    }
    return 0;
}

void match_start(Team *a)
{
    Match *match = a->match;
    log_server("MATCH_START match=%d team_a=%d team_b=%d", match->id, a->id, match->teams[1]->id);
    cJSON *event_data = cJSON_CreateObject();
    cJSON_AddNumberToObject(event_data, "match_id", match->id);
    broadcast(match, "MATCH_START", event_data);
    match->current = -1;
    next_turn(match);
}

static void finish(Match *match, int loser, const char *reason)
{
    match->deadline = 0;
    cJSON *event_data = cJSON_CreateObject();
    cJSON_AddNumberToObject(event_data, "winner_team_id", match->teams[1-loser]->id);
    cJSON_AddNumberToObject(event_data, "loser_team_id", match->teams[loser]->id);
    cJSON_AddStringToObject(event_data, "reason", reason);
    cJSON_AddNumberToObject(event_data, "turns", match->turns);
    cJSON *stats = cJSON_AddArrayToObject(event_data, "stats");
    for (int i = 0; i < MATCH_CAPACITY; i++) {
        Ship *ship = &match->ships[i];
        if (!ship->user) continue;
        cJSON *row = player(ship->user);
        cJSON_AddNumberToObject(row, "team_id", ship->user->team->id);
        cJSON_AddBoolToObject(row, "survived", ship->stats.hp > 0);
        cJSON_AddNumberToObject(row, "damage_dealt", ship->stats.damage_dealt);
        cJSON_AddItemToArray(stats, row);
    }
    broadcast(match, "MATCH_END", event_data);
    log_server("MATCH_END match=%d winner=%d loser=%d reason=%s turns=%d",
               match->id, match->teams[1-loser]->id, match->teams[loser]->id, reason, match->turns);
    Match **link = &matches;
    while (*link != match) link = &(*link)->next;
    *link = match->next;
    for (int side = 0; side < 2; side++) {
        match->teams[side]->match = NULL;
        team_cleanup(match->teams[side]);
    }
    free(match);
}

static int remaining(Match *match, int side)
{
    int alive = 0;
    for (int i = side; i < MATCH_CAPACITY; i += 2)
        if (match->ships[i].stats.hp) alive++;
    return alive;
}

static void skip_turn(Match *match, const char *reason)
{
    User *user = match->ships[match->current].user;
    log_server("TURN_SKIPPED match=%d player=%s reason=%s", match->id, user->username, reason);
    update(match, user, "TURN_SKIPPED", reason);
    next_turn(match);
}

void match_presence(User *user, int replaced)
{
    Match *match = user->team->match;
    for (int i = 0; i < MATCH_CAPACITY; i++)
        if (match->ships[i].user == user)
            match->ships[i].offline_deadline = user->conn || !match->ships[i].stats.hp ? 0 : millis(CLOCK_MONOTONIC) + OFFLINE_TIMEOUT_MS;
    if (user->conn) {
        cJSON *event_data = cJSON_CreateObject();
        cJSON_AddNumberToObject(event_data, "match_id", match->id);
        cJSON_AddItemToObject(event_data, "state", match_snapshot(match, user->team));
        send_event(user->conn, "MATCH_RESUME", event_data);
        if (!replaced) update(match, user, "RECONNECTED", NULL);
        if (!match->deadline) next_turn(match);
    } else {
        update(match, user, "DISCONNECTED", NULL);
        if (match->deadline && match->ships[match->current].user == user) {
            skip_turn(match, "DISCONNECTED");
        }
    }
}

/* Hết hạn trước khi xử lý yêu cầu. Trả timeout cho poll. */
int match_timers(void)
{
    int64_t now = millis(CLOCK_MONOTONIC), nearest = 0;
    for (Match *match = matches, *next; match; match = next) {
        next = match->next;
        int64_t limit = 0;
        int ended = 0;
        for (int i = 0; i < MATCH_CAPACITY && !ended; i++) {
            Ship *ship = &match->ships[i];
            if (!ship->stats.hp) ship->offline_deadline = 0;     /* đã bị bắn hạ trong lúc offline */
            if (!ship->offline_deadline) continue;
            if (ship->offline_deadline > now) {
                if (!limit || ship->offline_deadline < limit) limit = ship->offline_deadline;
                continue;
            }
            /* Offline quá 120 s: tàu bị loại, không ai được thưởng coin. */
            ship->offline_deadline = 0;
            ship->stats.hp = 0;
            log_server("SHIP_DESTROYED match=%d user=%s reason=DISCONNECTED", match->id, ship->user->username);
            update(match, ship->user, "SHIP_DESTROYED", "DISCONNECTED");
            if (!remaining(match, i % 2)) {
                finish(match, i % 2, "FORFEIT");
                ended = 1;
            }
        }
        if (ended) continue;
        if (match->deadline && match->deadline <= now) {
            skip_turn(match, "TIMEOUT");
        }
        if (match->deadline && (!limit || match->deadline < limit)) limit = match->deadline;
        if (limit && (!nearest || limit < nearest)) nearest = limit;
    }
    return nearest ? (int)(nearest - now) : -1;
}

void match_clear(void)
{
    while (matches) {
        Match *match = matches;
        matches = match->next;
        free(match);
    }
}

static int attack(Conn *conn, Match *match, Ship *from, int my_turn, const cJSON *request)
{
    int target, missiles = 0, idx[SHIP_GUNS], n = 0, extra = 0;
    const cJSON *indexes = cJSON_GetObjectItemCaseSensitive(request, "indexes");
    if (!request_int(request, "target", &target)) return RC_SYNTAX_ERROR;
    if (cJSON_GetObjectItemCaseSensitive(request, "missiles") && !request_int(request, "missiles", &missiles))
        return RC_SYNTAX_ERROR;
    if (indexes && !cJSON_IsArray(indexes)) return RC_SYNTAX_ERROR;
    for (const cJSON *it = indexes ? indexes->child : NULL; it; it = it->next) {
        if (!cJSON_IsNumber(it) || it->valuedouble != it->valueint) return RC_SYNTAX_ERROR;
        if (n < SHIP_GUNS) idx[n++] = it->valueint;
        else extra = 1;
    }
    if (!my_turn) return RC_INVALID_TURN;
    Ship *to = NULL;
    for (int i = 1 - match->current % 2; i < MATCH_CAPACITY; i += 2)
        if (match->ships[i].user && match->ships[i].stats.hp && match->ships[i].user->id == target) to = &match->ships[i];
    int damage, armor_lost, hp_lost;
    if (!to || extra) return RC_INVALID_ATTACK;
    int rc = ship_fire(&from->stats, idx, n, missiles, &damage);
    if (rc) return rc;
    ship_hit(&to->stats, damage, &armor_lost, &hp_lost);
    from->stats.damage_dealt += armor_lost + hp_lost;
    int destroyed = !to->stats.hp;
    if (destroyed) from->stats.coin += SHIP_KILL_COIN;

    respond(conn, RC_OK, NULL, NULL);
    cJSON *event_data = cJSON_CreateObject();
    cJSON_AddStringToObject(event_data, "action", "ATTACK");
    cJSON_AddItemToObject(event_data, "attacker", player(from->user));
    cJSON_AddItemToObject(event_data, "target", player(to->user));
    cJSON *list = cJSON_AddArrayToObject(event_data, "indexes");
    for (int k = 0; k < n; k++) cJSON_AddItemToArray(list, cJSON_CreateNumber(idx[k]));
    cJSON_AddNumberToObject(event_data, "missiles", missiles);
    cJSON_AddNumberToObject(event_data, "damage", damage);
    cJSON_AddNumberToObject(event_data, "armor_lost", armor_lost);
    cJSON_AddNumberToObject(event_data, "hp_lost", hp_lost);
    cJSON_AddBoolToObject(event_data, "destroyed", destroyed);
    broadcast(match, "MATCH_UPDATE", event_data);
    if (destroyed) {
        log_server("SHIP_DESTROYED match=%d attacker=%s target=%s", match->id,
                   from->user->username, to->user->username);
        update(match, to->user, "SHIP_DESTROYED", "ATTACK");
    }
    int target_side = (to - match->ships) % 2;
    if (!remaining(match, target_side)) finish(match, target_side, "ELIMINATED");
    else next_turn(match);
    return 0;
}

static int match_command(Conn *conn, const cJSON *request, const char *cmd)
{
    Team *team = conn->user->team;
    Match *match = team ? team->match : NULL;
    if (!match) return RC_NOT_IN_MATCH;
    if (!strcmp(cmd, "GAME_STATE")) {
        cJSON *data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "state", match_snapshot(match, team));
        respond(conn, RC_OK, NULL, data);
        return 0;
    }
    Ship *me = NULL;
    for (int i = 0; i < MATCH_CAPACITY; i++)
        if (match->ships[i].user == conn->user) me = &match->ships[i];
    int my_turn = match->deadline && me == &match->ships[match->current];
    int value, healed, rc;
    cJSON *event_data;

    if (!strcmp(cmd, "ATTACK")) return attack(conn, match, me, my_turn, request);
    if (!strcmp(cmd, "BUY")) {
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(request, "item");
        if (!cJSON_IsString(item) || !request_int(request, "qty", &value)) return RC_SYNTAX_ERROR;
        if (!my_turn) return RC_INVALID_TURN;
        rc = ship_buy(&me->stats, item->valuestring, value);
        if (rc) return rc;
        respond(conn, RC_OK, NULL, NULL);
        event_data = update_data(conn->user, "PURCHASE");
        cJSON_AddStringToObject(event_data, "item", item->valuestring);
        cJSON_AddNumberToObject(event_data, "qty", value);
        log_server("PURCHASE match=%d user=%s item=%s qty=%d coin=%d", match->id, conn->user->username,
                   item->valuestring, value, me->stats.coin);
    } else if (!strcmp(cmd, "REPAIR")) {
        if (!request_int(request, "hp", &value) || value < 1) return RC_SYNTAX_ERROR;
        if (!my_turn) return RC_INVALID_TURN;
        rc = ship_repair(&me->stats, value, &healed);
        if (rc) return rc;
        respond(conn, RC_OK, NULL, NULL);
        event_data = update_data(conn->user, "REPAIR");
        cJSON_AddNumberToObject(event_data, "hp", healed);
    } else {
        if (!request_int(request, "index", &value) || value < 0 || value >= SHIP_GUNS) return RC_SYNTAX_ERROR;
        if (!me->stats.hp) return RC_INVALID_TURN;
        rc = ship_reload(&me->stats, value);
        if (rc) return rc;
        respond(conn, RC_OK, NULL, NULL);
        event_data = update_data(conn->user, "RELOAD");
        cJSON_AddNumberToObject(event_data, "index", value);
    }
    broadcast(match, "MATCH_UPDATE", event_data);
    return 0;
}

void cmd_match(Conn *conn, const cJSON *request)
{
    match_timers();
    const char *cmd = request_string(request, "cmd");
    int error = match_command(conn, request, cmd);
    if (error) respond(conn, error, NULL, NULL);
}
