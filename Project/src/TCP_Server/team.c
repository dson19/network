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

// Tạo JSON chứa ID và tên người chơi để dùng trong danh sách và sự kiện.
cJSON *player(User *user)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "user_id", user->id);
    cJSON_AddStringToObject(data, "username", user->username);
    return data;
}

// Bổ sung team_id cho LOGIN và WHOAMI. Giá trị null nghĩa là người chơi chưa có đội.
cJSON *team_identity(User *user)
{
    cJSON *data = player(user);
    if (user->team) cJSON_AddNumberToObject(data, "team_id", user->team->id);
    else cJSON_AddNullToObject(data, "team_id");
    return data;
}

// Tạo thông tin rút gọn gồm ID và tên đội để gửi cho client.
cJSON *team_info(Team *team)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddNumberToObject(data, "team_id", team->id);
    cJSON_AddStringToObject(data, "team_name", team->name);
    return data;
}

// Gửi TEAM_UPDATE cho thành viên đang kết nối để đồng bộ đội hình, quyền đội trưởng và trạng thái online.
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

// Xóa đơn do người chơi gửi hoặc gửi tới đội chỉ định. Truyền NULL để bỏ qua tiêu chí tương ứng.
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

// Xóa mọi đơn xin vào đội khi đội bắt đầu trận.
void team_clear_requests(Team *team)
{
    clear_pending(NULL, team);
}

// Tìm đội theo ID trong danh sách của server. Trả NULL nếu không tìm thấy.
Team *team_find(int id)
{
    for (Team *team = teams; team; team = team->next)
        if (team->id == id) return team;
    return NULL;
}

// Thêm người chơi vào ô trống đầu tiên, hủy thách đấu, dọn đơn chờ rồi báo đội hình mới.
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

// Xóa đơn xin vào đội, gỡ đội khỏi danh sách và giải phóng bộ nhớ của đội.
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

// Khi người chơi đăng nhập lại, cập nhật kết nối trong trận hoặc báo trạng thái mới cho cả đội.
void team_online(User *user, int replaced)
{
    if (!user->team) return;
    if (user->team->match) match_presence(user, replaced);
    else team_update(user->team);
}

// Xóa đơn đã gửi. Nếu đang đấu thì báo mất kết nối cho trận, ngoài trận thì gỡ người offline khỏi đội.
void team_offline(User *user)
{
    clear_pending(user, NULL);
    if (!user->team) return;
    if (user->team->match) match_presence(user, 0);
    else team_cleanup(user->team);
}

// Khi các phiên đã đóng, giải phóng các trận trước rồi dọn toàn bộ đội.
void team_clear(void)
{
    match_clear();
    while (teams) team_cleanup(teams);
}

/* request_parse đã kiểm tra UTF-8. Chỉ đếm tới ký tự cuối không phải khoảng trắng. */
// Cắt khoảng trắng hai đầu và chép tên hợp lệ vào name. Loại tên rỗng, quá dài hoặc chứa ký tự điều khiển.
static int team_name(const char *text, char *name)
{
    if (!text) return 0;
    const unsigned char *p = (const unsigned char *)text;
    const unsigned char *start = NULL, *end = NULL;
    int count = 0;
    while (*p) {
        const unsigned char *first = p;
        unsigned cp = *p++;
        if (cp >= 0xc0) {
            cp &= cp < 0xe0 ? 31 : cp < 0xf0 ? 15 : 7;
            while ((*p & 0xc0) == 0x80) cp = (cp << 6) | (*p++ & 63);
        }
        if (cp < 32 || (cp >= 0x7f && cp <= 0x9f)) return 0;
        int space = cp == 32 || cp == 0xa0 || cp == 0x1680 ||
                    (cp >= 0x2000 && cp <= 0x200a) || cp == 0x2028 ||
                    cp == 0x2029 || cp == 0x202f || cp == 0x205f || cp == 0x3000;
        if (!start && space) continue;
        if (!start) start = first;
        count++;
        if (!space) {
            if (count > TEAM_NAME_MAX) return 0;
            end = p;
        }
    }
    if (!end) return 0;
    memcpy(name, start, end - start);
    name[end - start] = 0;
    return 1;
}

// Kiểm tra tên và tư cách thành viên rồi lập đội mới với người gửi làm đội trưởng.
static int create_team(Conn *conn, const char *text)
{
    char name[TEAM_NAME_MAX * 4 + 1];
    if (!team_name(text, name)) return RC_SYNTAX_ERROR;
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

// Tạo mảng teams cho sảnh chờ, gồm thông tin đội, đội trưởng, số thành viên và trạng thái trận.
static void list_teams(cJSON *data)
{
    cJSON *rows = cJSON_AddArrayToObject(data, "teams");
    for (Team *team = teams; team; team = team->next) {
        cJSON *row = cJSON_CreateObject();
        cJSON_AddNumberToObject(row, "team_id", team->id);
        cJSON_AddStringToObject(row, "name", team->name);
        cJSON_AddItemToObject(row, "captain", player(team->captain));
        cJSON_AddNumberToObject(row, "size", team->size);
        cJSON_AddStringToObject(row, "state", team->match ? "IN_MATCH" : "IDLE");
        cJSON_AddItemToArray(rows, row);
    }
}

// Tạo mảng requests chỉ gồm những người đang chờ được duyệt vào đội này.
static void list_join_requests(Team *team, cJSON *data)
{
    cJSON *rows = cJSON_AddArrayToObject(data, "requests");
    for (Pending *entry = pending; entry; entry = entry->next) {
        if (entry->team != team) continue;
        cJSON_AddItemToArray(rows, player(entry->user));
    }
}

// Trả danh sách đội cho người đã đăng nhập. Chỉ đội trưởng được xem đơn xin vào và lời thách đấu của đội.
void cmd_list(Conn *conn, const cJSON *request)
{
    match_timers();
    const char *cmd = request_string(request, "cmd");
    Team *team = conn->user->team;
    int all_teams = strcmp(cmd, "TEAM_LIST") == 0;
    if (!all_teams && (!team || team->captain != conn->user)) {
        respond(conn, RC_NOT_CAPTAIN, NULL, NULL);
        return;
    }

    cJSON *data = cJSON_CreateObject();
    if (all_teams)
        list_teams(data);
    else if (strcmp(cmd, "TEAM_JOIN_LIST") == 0)
        list_join_requests(team, data);
    else
        challenge_list(team, data);
    respond(conn, RC_OK, NULL, data);
}

// Kiểm tra đội còn nhận người và đơn chưa trùng, rồi lưu đơn chờ và báo đội trưởng.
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

// Xóa đơn đã xử lý, báo kết quả cho người xin vào và chỉ thêm thành viên khi đội trưởng đồng ý.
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

// Gỡ thành viên được chọn, gửi KICKED nếu họ còn kết nối rồi cập nhật đội hình cho những người còn lại.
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

// Hủy thách đấu, gỡ liên kết của mọi thành viên, báo TEAM_DELETED cho các thành viên khác rồi xóa đội.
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

// Xử lý WHOAMI hoặc chọn thao tác theo cmd. Chỉ đội trưởng ngoài trận được duyệt đơn, kick hoặc giải tán đội.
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

// Xử lý các mốc hết hạn của trận trước khi kiểm tra đội, rồi trả lỗi nếu handle_team thất bại.
void cmd_team(Conn *conn, const cJSON *request)
{
    match_timers();
    int error = handle_team(conn, request);
    if (error) respond(conn, error, NULL, NULL);
}
