#include "team.h"
#include "challenge.h"
#include "match.h"
#include "request.h"

#include <stdlib.h>
#include <string.h>

typedef struct Pending {
    User *user;
    Team *team;
    struct Pending *next;
} Pending;

static Team *teams;
static Pending *pending;
static int next_team_id;

cJSON *player(User *user)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "user_id", user->id);
    cJSON_AddStringToObject(data, "username", user->username);
    return data;
}

cJSON *team_identity(User *user)
{
    cJSON *data = player(user);
    if (user->team) cJSON_AddNumberToObject(data, "team_id", user->team->id);
    else cJSON_AddNullToObject(data, "team_id");
    return data;
}

cJSON *team_info(Team *team)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "team_id", team->id);
    cJSON_AddStringToObject(data, "team_name", team->name);
    return data;
}

static void team_update(Team *team)
{
    cJSON *data = team_info(team);
    cJSON *members = cJSON_AddArrayToObject(data, "members");
    for (int i = 0; i < TEAM_CAPACITY; i++) {
        User *user = team->members[i];
        if (!user) continue;
        cJSON *member = player(user);
        cJSON_AddNumberToObject(member, "slot", i);
        cJSON_AddBoolToObject(member, "is_captain", user == team->captain);
        cJSON_AddBoolToObject(member, "online", user->conn != NULL);
        cJSON_AddItemToArray(members, member);
    }
    for (int i = 0; i < TEAM_CAPACITY; i++) {
        User *user = team->members[i];
        if (user && user->conn) send_event(user->conn, "TEAM_UPDATE", cJSON_Duplicate(data, 1));
    }
    cJSON_Delete(data);
}

static void clear_pending(User *user, Team *team)
{
    Pending **link = &pending;
    while (*link) {
        Pending *entry = *link;
        if (entry->user == user || entry->team == team) {
            *link = entry->next;
            free(entry);
        } else link = &entry->next;
    }
}

void team_clear_requests(Team *team)
{
    clear_pending(NULL, team);
}

Team *team_find(int id)
{
    for (Team *team = teams; team; team = team->next)
        if (team->id == id) return team;
    return NULL;
}

static void add_member(User *user, Team *team)
{
    challenge_cancel_all(team);
    user->team = team;
    int i = 0;
    while (team->members[i]) i++;
    team->members[i] = user;
    team->size++;
    clear_pending(user, team->size == TEAM_CAPACITY ? team : NULL);
    team_update(team);
}

/* Gỡ thành viên, giữ nguyên số slot của những người còn lại. */
static void drop_member(Team *team, User *user)
{
    for (int i = 0; i < TEAM_CAPACITY; i++)
        if (team->members[i] == user) team->members[i] = NULL;
    user->team = NULL;
    team->size--;
}

static void free_team(Team *team)
{
    clear_pending(NULL, team);
    Team **link = &teams;
    while (*link != team) link = &(*link)->next;
    *link = team->next;
    free(team);
}

/*
 * Sau khi có người rời đội (đăng xuất, bị xóa, hết trận): hủy thách đấu vì thành viên đổi,
 * chọn đội trưởng mới là người có slot nhỏ nhất nếu cần, xóa đội rỗng, báo đội hình.
 */
static void update_after_removal(Team *team)
{
    challenge_cancel_all(team);
    User *first = NULL;
    for (int i = 0; i < TEAM_CAPACITY && !first; i++) first = team->members[i];
    if (!first) {
        free_team(team);
        return;
    }
    if (team->captain->team != team) team->captain = first;
    team_update(team);
}

/* Sau trận hoặc khi rời phiên ngoài trận: người offline rời đội. */
void team_cleanup(Team *team)
{
    for (int i = 0; i < TEAM_CAPACITY; i++) {
        User *user = team->members[i];
        if (user && !user->conn) drop_member(team, user);
    }
    update_after_removal(team);
}

void team_online(User *user, int replaced)
{
    if (!user->team) return;
    if (user->team->match) match_presence(user, replaced);
    else team_update(user->team);
}

void team_offline(User *user)
{
    clear_pending(user, NULL);
    if (!user->team) return;
    if (user->team->match) match_presence(user, 0);
    else team_cleanup(user->team);
}

void team_clear(void)
{
    match_clear();
    while (teams) team_cleanup(teams);
}

static int create_team(Conn *conn, const char *name)
{
    if (!name || !*name) return RC_SYNTAX_ERROR;
    int count = 0;
    for (const unsigned char *s = (const unsigned char *)name; *s; s++) {
        if (*s < 32) return RC_SYNTAX_ERROR;
        if ((*s & 0xc0) != 0x80 && ++count > TEAM_NAME_MAX) return RC_SYNTAX_ERROR;
    }
    if (conn->user->team) return RC_ALREADY_IN_TEAM;
    for (Team *team = teams; team; team = team->next)
        if (!strcmp(team->name, name)) return RC_TEAM_NAME_TAKEN;
    Team *team = calloc(1, sizeof *team);
    if (!team) return RC_INTERNAL_ERROR;
    strcpy(team->name, name);
    team->id = ++next_team_id;
    team->captain = conn->user;
    team->next = teams;
    teams = team;
    respond(conn, RC_OK, NULL, team_info(team));
    add_member(conn->user, team);
    return 0;
}

int team_page_append(TeamPage *page, cJSON *array, cJSON *row)
{
    char *text = cJSON_PrintUnformatted(row);
    if (!text) {
        cJSON_Delete(row);
        page->error = RC_INTERNAL_ERROR;
        return 0;
    }
    size_t bytes = strlen(text) + 1;  /* kể cả dấu phẩy */
    free(text);
    if (bytes > page->remaining) {
        cJSON_Delete(row);
        cJSON_AddNumberToObject(page->data, "next_offset", page->offset + page->count);
        return 0;
    }
    cJSON_AddItemToArray(array, row);
    page->remaining -= bytes;
    page->count++;
    return 1;
}

static void list_teams(TeamPage *page)
{
    cJSON *rows = cJSON_AddArrayToObject(page->data, "teams");
    int index = 0;
    for (Team *team = teams; team; team = team->next) {
        if (index++ < page->offset) continue;
        cJSON *row = cJSON_CreateObject();
        cJSON_AddNumberToObject(row, "team_id", team->id);
        cJSON_AddStringToObject(row, "name", team->name);
        cJSON_AddItemToObject(row, "captain", player(team->captain));
        cJSON_AddNumberToObject(row, "size", team->size);
        cJSON_AddStringToObject(row, "state", team->match ? "IN_MATCH" : "IDLE");
        if (!team_page_append(page, rows, row)) break;
    }
}

static void list_join_requests(Team *team, TeamPage *page)
{
    cJSON *rows = cJSON_AddArrayToObject(page->data, "requests");
    int index = 0;
    for (Pending *entry = pending; entry; entry = entry->next) {
        if (entry->team != team) continue;
        if (index++ < page->offset) continue;
        if (!team_page_append(page, rows, player(entry->user))) break;
    }
}

void cmd_list(Conn *conn, const cJSON *request)
{
    match_timers();
    const char *cmd = request_string(request, "cmd");
    int offset = 0;
    if (cJSON_GetObjectItemCaseSensitive(request, "offset") &&
        (!request_int(request, "offset", &offset) || offset < 0)) {
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }
    Team *team = conn->user->team;
    int all_teams = strcmp(cmd, "TEAM_LIST") == 0;
    if (!all_teams && (!team || team->captain != conn->user)) {
        respond(conn, RC_NOT_CAPTAIN, NULL, NULL);
        return;
    }

    /* Chừa chỗ cho khung response, tên mảng, next_offset và CRLF. */
    TeamPage page = {
        .data = cJSON_CreateObject(),
        .offset = offset,
        .remaining = MAX_LINE_BYTES - 128
    };
    if (all_teams)
        list_teams(&page);
    else if (strcmp(cmd, "TEAM_JOIN_LIST") == 0)
        list_join_requests(team, &page);
    else
        challenge_list(team, &page);
    respond(conn, page.error ? page.error : RC_OK, NULL, page.data);
}

static int join_request(Conn *conn, Team *team)
{
    User *user = conn->user;
    if (!team) return RC_TEAM_NOT_FOUND;
    if (user->team) return RC_ALREADY_IN_TEAM;
    if (team->match || team->size == TEAM_CAPACITY) return RC_TEAM_UNAVAILABLE;
    for (Pending *entry = pending; entry; entry = entry->next)
        if (entry->user == user && entry->team == team) return RC_ALREADY_PENDING;
    Pending *entry = malloc(sizeof *entry);
    if (!entry) return RC_INTERNAL_ERROR;
    *entry = (Pending){user, team, pending};
    pending = entry;
    respond(conn, RC_OK, NULL, NULL);
    send_event(team->captain->conn, "JOIN_REQUEST", player(user));
    return 0;
}

static int join_reply(Conn *conn, Team *team, int user_id, int accept)
{
    Pending **link = &pending;
    while (*link && ((*link)->team != team || (*link)->user->id != user_id))
        link = &(*link)->next;
    Pending *entry = *link;
    if (!entry) return RC_REQUEST_NOT_FOUND;
    User *user = entry->user;
    *link = entry->next;
    free(entry);
    respond(conn, RC_OK, NULL, NULL);
    cJSON *data = team_info(team);
    cJSON_AddBoolToObject(data, "accepted", accept);
    send_event(user->conn, "JOIN_RESULT", data);
    if (accept) add_member(user, team);
    return 0;
}

static int kick_member(Conn *conn, Team *team, int user_id)
{
    User *user = NULL;
    for (int i = 0; i < TEAM_CAPACITY; i++)
        if (team->members[i] && team->members[i]->id == user_id) user = team->members[i];
    if (!user || user == conn->user) return RC_NOT_A_MEMBER;
    respond(conn, RC_OK, NULL, NULL);
    drop_member(team, user);
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "team_id", team->id);
    cJSON_AddItemToObject(data, "by", player(conn->user));
    if (user->conn) send_event(user->conn, "KICKED", data);
    else cJSON_Delete(data);
    update_after_removal(team);
    return 0;
}

static int delete_team(Conn *conn, Team *team)
{
    respond(conn, RC_OK, NULL, NULL);
    challenge_cancel_all(team);
    for (int i = 0; i < TEAM_CAPACITY; i++) {
        User *user = team->members[i];
        if (!user) continue;
        user->team = NULL;
        if (user == conn->user || !user->conn) continue;
        cJSON *data = cJSON_CreateObject();
        cJSON_AddNumberToObject(data, "team_id", team->id);
        cJSON_AddItemToObject(data, "by", player(conn->user));
        send_event(user->conn, "TEAM_DELETED", data);
    }
    free_team(team);
    return 0;
}

static int handle_team(Conn *conn, const cJSON *request)
{
    const char *cmd = request_string(request, "cmd");
    User *user = conn->user;
    Team *team = user->team;
    if (strcmp(cmd, "WHOAMI") == 0) {
        cJSON *data = team_identity(user);
        cJSON_AddBoolToObject(data, "is_captain", team && team->captain == user);
        cJSON_AddStringToObject(data, "state", team && team->match ? "IN_MATCH" : "IDLE");
        respond(conn, RC_OK, NULL, data);
        return 0;
    }
    if (strcmp(cmd, "TEAM_CREATE") == 0)
        return create_team(conn, request_string(request, "name"));
    if (strcmp(cmd, "TEAM_JOIN_REQUEST") == 0) {
        int team_id;
        if (!request_int(request, "team_id", &team_id)) return RC_SYNTAX_ERROR;
        return join_request(conn, team_find(team_id));
    }

    /* Kiểm tra cú pháp trước quyền đội trưởng để giữ thứ tự mã lỗi. */
    int deleting = strcmp(cmd, "TEAM_DELETE") == 0;
    int replying = strcmp(cmd, "TEAM_JOIN_REPLY") == 0;
    int user_id;
    const cJSON *answer = cJSON_GetObjectItemCaseSensitive(request, "accept");
    if (!deleting && !request_int(request, "user_id", &user_id)) return RC_SYNTAX_ERROR;
    if (replying && !cJSON_IsBool(answer)) return RC_SYNTAX_ERROR;
    if (!team || team->captain != user) return RC_NOT_CAPTAIN;
    if (team->match) return RC_TEAM_UNAVAILABLE;

    if (deleting) return delete_team(conn, team);
    if (replying) return join_reply(conn, team, user_id, cJSON_IsTrue(answer));
    return kick_member(conn, team, user_id);
}

void cmd_team(Conn *conn, const cJSON *request)
{
    match_timers();
    int error = handle_team(conn, request);
    if (error) respond(conn, error, NULL, NULL);
}
