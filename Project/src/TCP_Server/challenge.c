#include "challenge.h"
#include "match.h"
#include "request.h"

#include <stdlib.h>
#include <string.h>

typedef struct Challenge {
    Team *from, *to;
    int accepted;
    struct Challenge *next;
} Challenge;

static Challenge *challenges;

/* Mỗi cặp đội chỉ có một lời thách đấu, bất kể bên nào gửi trước.
 * Trả về liên kết để bên gọi có thể xóa ngay mà không duyệt lại. */
static Challenge **find_pair(Team *a, Team *b)
{
    Challenge **link = &challenges;
    while (*link) {
        Challenge *entry = *link;
        if ((entry->from == a && entry->to == b) ||
            (entry->from == b && entry->to == a)) break;
        link = &entry->next;
    }
    return link;
}

// Gỡ một lời thách đấu khỏi danh sách và giải phóng bộ nhớ, không gửi thông báo.
static void remove_challenge(Challenge **link)
{
    Challenge *entry = *link;
    *link = entry->next;
    free(entry);
}

// Xóa lời thách đấu rồi gửi CHALLENGE_CANCELLED cho các đội trưởng còn kết nối.
static void cancel_challenge(Challenge **link)
{
    Team *from = (*link)->from;
    Team *to = (*link)->to;
    remove_challenge(link);
    if (from->captain->conn)
        send_event(from->captain->conn, "CHALLENGE_CANCELLED", team_info(to));
    if (to->captain->conn)
        send_event(to->captain->conn, "CHALLENGE_CANCELLED", team_info(from));
}

// Hủy mọi lời thách đấu đội đã gửi hoặc nhận, kể cả lời đã được chấp nhận.
void challenge_cancel_all(Team *team)
{
    Challenge **link = &challenges;
    while (*link) {
        if ((*link)->from == team || (*link)->to == team)
            cancel_challenge(link);
        else
            link = &(*link)->next;
    }
}

// Tách lời thách đấu thành hai danh sách nhận và gửi, kèm thông tin đối thủ và trạng thái chấp nhận.
void challenge_list(Team *team, cJSON *data)
{
    cJSON *incoming = cJSON_AddArrayToObject(data, "incoming");
    cJSON *outgoing = cJSON_AddArrayToObject(data, "outgoing");
    for (Challenge *entry = challenges; entry; entry = entry->next) {
        if (entry->from != team && entry->to != team) continue;
        int sent = entry->from == team;
        cJSON *row = team_info(sent ? entry->to : entry->from);
        cJSON_AddBoolToObject(row, "accepted", entry->accepted);
        cJSON_AddItemToArray(sent ? outgoing : incoming, row);
    }
}

// Lưu lời thách đấu đang chờ, xác nhận với bên gửi và báo CHALLENGE cho đội trưởng đối phương.
static int send_challenge(Conn *conn, Team *from, Team *to)
{
    Challenge *entry = malloc(sizeof *entry);
    if (!entry) return RC_INTERNAL_ERROR;
    *entry = (Challenge){from, to, 0, challenges};
    challenges = entry;
    respond(conn, RC_OK, NULL, NULL);
    send_event(to->captain->conn, "CHALLENGE", team_info(from));
    return 0;
}

// Báo kết quả cho bên gửi. Nếu đồng ý thì giữ lời thách đấu để chờ bắt đầu trận, nếu từ chối thì xóa.
static int reply_challenge(Conn *conn, Challenge **link, int accept)
{
    Challenge *entry = *link;
    if (entry->accepted) return RC_CHALLENGE_NOT_FOUND;
    Conn *sender = entry->from->captain->conn;
    cJSON *result = team_info(entry->to);
    cJSON_AddBoolToObject(result, "accepted", accept);
    if (accept) entry->accepted = 1;
    else remove_challenge(link);
    respond(conn, RC_OK, NULL, NULL);
    send_event(sender, "CHALLENGE_RESULT", result);
    return 0;
}

// Tạo trận từ lời đã được chấp nhận, dọn các lời thách đấu và đơn xin vào của hai đội rồi bắt đầu trận.
static int start_challenge(Conn *conn, Challenge **link)
{
    Team *from = (*link)->from;
    Team *to = (*link)->to;
    if (!(*link)->accepted) return RC_CHALLENGE_NOT_FOUND;
    int error = match_create(from, to);
    if (error) return error;

    /* Chỉ hủy các lời khác sau khi tạo trận thành công, trước MATCH_START. */
    respond(conn, RC_OK, NULL, NULL);
    remove_challenge(link);
    challenge_cancel_all(from);
    challenge_cancel_all(to);
    team_clear_requests(from);
    team_clear_requests(to);
    match_start(from);
    return 0;
}

// Kiểm tra tham số, quyền đội trưởng, quân số và trạng thái hai đội trước khi gửi, trả lời, bắt đầu hoặc hủy.
static int handle_challenge(Conn *conn, const cJSON *request)
{
    const char *cmd = request_string(request, "cmd");
    int sending = strcmp(cmd, "CHALLENGE_SEND") == 0;
    int replying = strcmp(cmd, "CHALLENGE_REPLY") == 0;
    const cJSON *answer = cJSON_GetObjectItemCaseSensitive(request, "accept");
    int team_id;
    if (!request_int(request, "team_id", &team_id) || (replying && !cJSON_IsBool(answer)))
        return RC_SYNTAX_ERROR;

    Team *mine = conn->user->team;
    if (!mine || mine->captain != conn->user) return RC_NOT_CAPTAIN;
    if (mine->match) return RC_TEAM_UNAVAILABLE;
    Team *other = team_find(team_id);
    if (!other) return sending ? RC_TEAM_NOT_FOUND : RC_CHALLENGE_NOT_FOUND;
    if (mine == other) return sending ? RC_SAME_TEAM : RC_CHALLENGE_NOT_FOUND;
    if (other->match || mine->size != other->size) return RC_TEAM_UNAVAILABLE;

    Challenge **link = find_pair(mine, other);
    if (sending) {
        if (*link) return RC_ALREADY_PENDING;
        return send_challenge(conn, mine, other);
    }

    Team *sender = replying ? other : mine;
    if (!*link || (*link)->from != sender) return RC_CHALLENGE_NOT_FOUND;
    if (replying) return reply_challenge(conn, link, cJSON_IsTrue(answer));
    if (strcmp(cmd, "CHALLENGE_START") == 0) return start_challenge(conn, link);

    respond(conn, RC_OK, NULL, NULL);
    cancel_challenge(link);
    return 0;
}

// Xử lý các mốc hết hạn của trận trước khi xét lệnh thách đấu và gửi phản hồi nếu có lỗi.
void cmd_challenge(Conn *conn, const cJSON *request)
{
    match_timers();
    int error = handle_challenge(conn, request);
    if (error) respond(conn, error, NULL, NULL);
}
