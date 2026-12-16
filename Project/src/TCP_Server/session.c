/*
 * Tài khoản và phiên: REGISTER, LOGIN, LOGOUT.
 *
 * Phiên = cặp con trỏ conn->user và user->conn. Mỗi tài khoản chỉ có 1 phiên:
 * đăng nhập ở kết nối mới thì kết nối cũ nhận FORCE_LOGOUT (REPLACED) và bị đóng.
 *
 * Việc chậm (băm mật khẩu, đọc tài khoản) chạy trên thread pool; việc ghi file chạy
 * trên luồng ghi file. Trong lúc chờ, kết nối ở trạng thái busy nên các request
 * sau của nó nằm chờ trong buffer nhận, giữ đúng thứ tự.
 */
#include "session.h"

#include <stdio.h>
#include <string.h>

#include "cache.h"
#include "team.h"
#include "dispatch.h"
#include "log.h"
#include "protocol.h"
#include "storage.h"

/* ------------------------------ tiện ích ------------------------------ */

/* Lấy tham số chuỗi; NULL nếu thiếu hoặc sai kiểu. */
static const char *get_str(const cJSON *req, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static Job *job_for(Conn *c, JobType type)
{
    Job *j = job_new(type);
    if (j) {
        j->fd = c->fd;
        j->conn_id = c->id;
    }
    return j;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    snprintf(dst, cap, "%s", src);
}

/* Gắn phiên: conn <-> user. */
static void attach(Conn *c, User *u)
{
    c->user = u;
    u->conn = c;
    c->state = CS_LOGGED_IN;
}

/* Gỡ phiên khỏi kết nối. */
static void detach(Conn *c)
{
    if (c->user) {
        if (c->user->conn == c) {
            c->user->conn = NULL;
            team_offline(c->user);
        }
        c->user = NULL;
    }
    if (c->state == CS_LOGGED_IN)
        c->state = CS_CONNECTED;
}

void session_on_close(Conn *c)
{
    detach(c);
}

void session_force_logout(Conn *c, const char *reason)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "reason", reason);
    send_event(c, "FORCE_LOGOUT", data);
    detach(c);
}

/* ------------------------------ nạp từ file ------------------------------ */

static void load_one(int64_t id, const char *username, int locked, void *arg)
{
    int *count = arg;
    if (cache_add(id, username, locked))
        (*count)++;
}

int session_load_users(const char *accounts_path)
{
    int count = 0;
    int rc = storage_load_users(load_one, &count);
    if (rc != STORAGE_OK)
        return -1;
    printf("Loaded %d account(s) from %s\n", count, accounts_path);
    return 0;
}

/* -------------------------------- lệnh -------------------------------- */

void cmd_register(Conn *c, const cJSON *req)
{
    if (c->user) {
        respond(c, RC_ALREADY_LOGGED_IN, NULL, NULL);
        return;
    }
    const char *name = get_str(req, "username");
    const char *pw = get_str(req, "password");
    if (!name || !pw) {
        respond(c, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }
    if (!proto_valid_username(name)) {
        respond(c, RC_WRONG_CREDENTIALS, NULL, NULL);
        return;
    }
    if (!proto_valid_password(pw)) {
        respond(c, RC_WRONG_CREDENTIALS, NULL, NULL);
        return;
    }
    if (cache_find(name)) {                /* đã có, hoặc đang có người đăng ký tên này */
        respond(c, RC_WRONG_CREDENTIALS, NULL, NULL);
        return;
    }

    /* Giữ chỗ tên trong RAM để 2 người không đăng ký trùng cùng lúc. */
    User *u = cache_add(0, name, 0);
    Job *j = job_for(c, JOB_HASH_NEW);
    if (!u || !j) {
        if (u)
            cache_remove(u);
        job_free(j);
        respond(c, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    u->pending = 1;
    copy_str(j->username, sizeof j->username, name);
    copy_str(j->pw, sizeof j->pw, pw);
    j->iterations = server_config()->pbkdf2_iterations;
    if (pool_submit_read(j) != 0) {
        cache_remove(u);
        job_free(j);
        respond(c, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn_set_busy(c, 1);
}

void cmd_login(Conn *c, const cJSON *req)
{
    if (c->user) {
        respond(c, RC_ALREADY_LOGGED_IN, NULL, NULL);
        return;
    }
    const char *name = get_str(req, "username");
    const char *pw = get_str(req, "password");
    if (!name || !pw) {
        respond(c, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }

    if (!proto_valid_password(pw)) {
        respond(c, RC_WRONG_CREDENTIALS, NULL, NULL);
        return;
    }
    Job *j = job_for(c, JOB_VERIFY_LOGIN);
    if (!j) {
        respond(c, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    /* Tên sai định dạng hoặc không tồn tại: vẫn cho pool băm thử (user_id = 0)
     * rồi trả 3003, để thời gian trả lời không lộ tên nào có tồn tại. */
    User *u = proto_valid_username(name) ? cache_find(name) : NULL;
    j->user_id = (u && !u->pending) ? u->id : 0;
    copy_str(j->username, sizeof j->username, u ? u->username : "");
    copy_str(j->pw, sizeof j->pw, pw);
    j->iterations = server_config()->pbkdf2_iterations;
    if (pool_submit_read(j) != 0) {
        job_free(j);
        respond(c, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    c->state = CS_AUTH_PENDING;
    conn_set_busy(c, 1);
}

void cmd_change_password(Conn *c, const cJSON *req)
{
    const char *old = get_str(req, "old_password");
    const char *next = get_str(req, "new_password");
    if (!old || !next) {
        respond(c, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }
    if (!proto_valid_password(old) || !proto_valid_password(next)) {
        respond(c, RC_WRONG_CREDENTIALS, NULL, NULL);
        return;
    }
    Job *j = job_for(c, JOB_CHANGE_PASSWORD);
    if (j) {
        j->user_id = c->user->id;
        j->iterations = server_config()->pbkdf2_iterations;
        copy_str(j->pw, sizeof j->pw, old);
        copy_str(j->new_pw, sizeof j->new_pw, next);
        if (pool_submit_read(j) == 0) {
            conn_set_busy(c, 1);
            return;
        }
        job_free(j);
    }
    respond(c, RC_INTERNAL_ERROR, NULL, NULL);
}

void cmd_logout(Conn *c, const cJSON *req)
{
    (void)req;
    respond(c, RC_OK, NULL, NULL);         /* ghi log khi vẫn còn biết tên người dùng */
    detach(c);
}

/* ------------------------- kết quả từ pool/writer ------------------------- */

static void finish_login(Conn *c, Job *j)
{
    c->state = CS_CONNECTED;
    if (j->status != JOB_STATUS_OK) {
        respond(c, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    User *u = j->ok ? cache_find(j->username) : NULL;
    if (!u || u->pending || u->id != j->user_id) {
        respond(c, RC_WRONG_CREDENTIALS, NULL, NULL);
        return;
    }
    if (u->locked) {
        respond(c, RC_WRONG_CREDENTIALS, NULL, NULL);
        return;
    }

    Conn *old = u->conn;
    attach(c, u);

    respond(c, RC_OK, NULL, team_identity(u));
    team_online(u, old != NULL);
    if (old) {
        session_force_logout(old, "REPLACED");
        conn_close(old, "replaced");
    }
}

/* REGISTER bước 2: đã băm xong, chuyển sang luồng ghi file để lưu tài khoản. */
static void register_hashed(Conn *c, Job *j)
{
    User *u = cache_find(j->username);
    if (j->status != JOB_STATUS_OK) {
        if (u && u->pending)
            cache_remove(u);
        if (c) {
            respond(c, RC_INTERNAL_ERROR, NULL, NULL);
            conn_set_busy(c, 0);
        }
        job_free(j);
        return;
    }
    /* Kể cả khi client đã ngắt kết nối, vẫn tạo tài khoản cho trọn vẹn. */
    j->type = JOB_W_INSERT_USER;
    pool_submit_write(j);
}

/* REGISTER bước 3: đã cấp id. */
static void register_inserted(Conn *c, Job *j)
{
    User *u = cache_find(j->username);
    int code = RC_OK;
    if (j->status == JOB_STATUS_OK && u && u->pending) {
        u->id = j->out_id;
        u->pending = 0;
    } else {
        if (u && u->pending)
            cache_remove(u);
        code = j->status == JOB_STATUS_CONSTRAINT ? RC_WRONG_CREDENTIALS : RC_INTERNAL_ERROR;
    }
    if (c) {
        cJSON *data = NULL;
        if (code == RC_OK) {
            data = cJSON_CreateObject();
            cJSON_AddNumberToObject(data, "user_id", (double)u->id);
            cJSON_AddStringToObject(data, "username", u->username);
            cJSON_AddNullToObject(data, "team_id");
        }
        respond(c, code, NULL, data);
        conn_set_busy(c, 0);
    }
    job_free(j);
}

void session_on_result(Job *j)
{
    Conn *c = conn_find(j->fd, j->conn_id);   /* NULL nếu kết nối đã đóng */
    switch (j->type) {
    case JOB_CHANGE_PASSWORD:
        if (c && j->ok && j->status == JOB_STATUS_OK) {
            j->type = JOB_W_PASSWORD;
            pool_submit_write(j);
            break;
        }
        /* fall through */
    case JOB_W_PASSWORD:
        if (c) {
            int code = j->status == JOB_STATUS_ERROR ? RC_INTERNAL_ERROR :
                       j->status == JOB_STATUS_CONSTRAINT || !j->ok ? RC_WRONG_CREDENTIALS : RC_OK;
            respond(c, code, NULL, NULL);
            conn_set_busy(c, 0);
        }
        job_free(j);
        break;
    case JOB_VERIFY_LOGIN:
        if (c) {
            finish_login(c, j);
            conn_set_busy(c, 0);
        }
        job_free(j);
        break;
    case JOB_HASH_NEW:
        register_hashed(c, j);
        break;
    case JOB_W_INSERT_USER:
        register_inserted(c, j);
        break;
    default:
        job_free(j);
        break;
    }
}
