/*
 * Tài khoản và phiên: REGISTER, LOGIN, CHANGE_PASSWORD, LOGOUT.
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
#include "request.h"
#include "protocol.h"
#include "storage.h"

/* ------------------------------ tiện ích ------------------------------ */

static Job *job_for(Conn *conn, JobType type)
{
    Job *job = job_new(type);
    if (job) {
        job->fd = conn->fd;
        job->conn_id = conn->id;
        job->iterations = server_config()->pbkdf2_iterations;
    }
    return job;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    snprintf(dst, cap, "%s", src);
}

/* Gắn phiên: conn <-> user. */
static void attach(Conn *conn, User *user)
{
    conn->user = user;
    user->conn = conn;
    conn->state = CS_LOGGED_IN;
}

/* Gỡ phiên khỏi kết nối. */
static void detach(Conn *conn)
{
    if (conn->user) {
        if (conn->user->conn == conn) {
            conn->user->conn = NULL;
            team_offline(conn->user);
        }
        conn->user = NULL;
    }
    if (conn->state == CS_LOGGED_IN)
        conn->state = CS_CONNECTED;
}

void session_on_close(Conn *conn)
{
    detach(conn);
}

void session_force_logout(Conn *conn, const char *reason)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "reason", reason);
    send_event(conn, "FORCE_LOGOUT", data);
    detach(conn);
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

void cmd_register(Conn *conn, const cJSON *request)
{
    if (conn->user) {
        respond(conn, RC_ALREADY_LOGGED_IN, NULL, NULL);
        return;
    }
    const char *name = request_string(request, "username");
    const char *pw = request_string(request, "password");
    if (!name || !pw) {
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }
    if (!proto_valid_username(name) || !proto_valid_password(pw) || cache_find(name)) {
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }

    /* Giữ chỗ tên trong RAM để 2 người không đăng ký trùng cùng lúc. */
    User *user = cache_add(0, name, 0);
    Job *job = job_for(conn, JOB_HASH_NEW);
    if (!user || !job) {
        if (user)
            cache_remove(user);
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    user->pending = 1;
    copy_str(job->username, sizeof job->username, name);
    copy_str(job->pw, sizeof job->pw, pw);
    if (pool_submit_read(job) != 0) {
        cache_remove(user);
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn_set_busy(conn, 1);
}

void cmd_login(Conn *conn, const cJSON *request)
{
    if (conn->user) {
        respond(conn, RC_ALREADY_LOGGED_IN, NULL, NULL);
        return;
    }
    const char *name = request_string(request, "username");
    const char *pw = request_string(request, "password");
    if (!name || !pw) {
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }

    if (!proto_valid_password(pw)) {
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }
    Job *job = job_for(conn, JOB_VERIFY_LOGIN);
    if (!job) {
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    /* Tên sai định dạng hoặc không tồn tại: vẫn cho pool băm thử (user_id = 0)
     * rồi trả 3003, để thời gian trả lời không lộ tên nào có tồn tại. */
    User *user = proto_valid_username(name) ? cache_find(name) : NULL;
    job->user_id = (user && !user->pending) ? user->id : 0;
    copy_str(job->username, sizeof job->username, user ? user->username : "");
    copy_str(job->pw, sizeof job->pw, pw);
    if (pool_submit_read(job) != 0) {
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn->state = CS_AUTH_PENDING;
    conn_set_busy(conn, 1);
}

void cmd_change_password(Conn *conn, const cJSON *request)
{
    const char *old = request_string(request, "old_password");
    const char *next = request_string(request, "new_password");
    if (!old || !next) {
        respond(conn, RC_SYNTAX_ERROR, NULL, NULL);
        return;
    }
    if (!proto_valid_password(old) || !proto_valid_password(next)) {
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }
    Job *job = job_for(conn, JOB_CHANGE_PASSWORD);
    if (!job) {
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    job->user_id = conn->user->id;
    copy_str(job->pw, sizeof job->pw, old);
    copy_str(job->new_pw, sizeof job->new_pw, next);
    if (pool_submit_read(job) != 0) {
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn_set_busy(conn, 1);
}

void cmd_logout(Conn *conn, const cJSON *request)
{
    (void)request;
    respond(conn, RC_OK, NULL, NULL);         /* ghi log khi vẫn còn biết tên người dùng */
    detach(conn);
}

/* ------------------------- kết quả từ pool/writer ------------------------- */

static void finish_login(Conn *conn, Job *job)
{
    conn->state = CS_CONNECTED;
    if (job->status != JOB_STATUS_OK) {
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    User *user = job->ok ? cache_find(job->username) : NULL;
    if (!user || user->pending || user->id != job->user_id || user->locked ||
        !storage_hash_matches(user->id, job->previous)) {
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }

    Conn *old = user->conn;
    /* Log LOGIN dùng danh tính trước request. Chỉ thay phiên nếu gửi được. */
    respond(conn, RC_OK, NULL, team_identity(user));
    if (conn->state == CS_CLOSING)
        return;
    attach(conn, user);
    team_online(user, old != NULL);
    if (old) {
        session_force_logout(old, "REPLACED");
        conn_close(old, "replaced");
    }
}

/* Chỉ luồng chính dùng hàng đợi này. Mỗi lần chỉ có một bản đang ghi. */
static JobQueue pending_changes;
static int saving;

int session_saving(void)
{
    return saving;
}

static void finish_change(Job *job, int code)
{
    Conn *conn = conn_find(job->fd, job->conn_id);
    cJSON *data = NULL;
    if (job->type == JOB_W_INSERT_USER) {
        User *user = cache_find(job->username);  /* đã giữ chỗ từ cmd_register */
        if (code == RC_OK) {
            user->id = job->user_id;
            user->pending = 0;
            if (conn) data = team_identity(user);
        } else {
            cache_remove(user);
        }
    }
    if (conn) {
        respond(conn, code, NULL, data);
        conn_set_busy(conn, 0);
    }
    job_free(job);
}

static void save_next(void)
{
    if (saving) return;
    Job *job;
    while ((job = job_queue_pop(&pending_changes)) != NULL) {
        int rc = storage_prepare(&job->snapshot, &job->user_id, job->username, job->previous,
                                 job->hash, job->salt, job->iterations);
        if (rc != STORAGE_OK) {
            finish_change(job, rc == STORAGE_CONSTRAINT ? RC_INVALID_CREDENTIALS : RC_INTERNAL_ERROR);
            continue;
        }
        saving = 1;
        pool_submit_write(job);
        return;
    }
}

static void queue_change(Job *job)
{
    job_queue_push(&pending_changes, job);
    save_next();
}

void session_on_result(Job *job)
{
    Conn *conn = conn_find(job->fd, job->conn_id);
    switch (job->type) {
    case JOB_VERIFY_LOGIN:
        if (conn) {
            finish_login(conn, job);
            conn_set_busy(conn, 0);
        }
        job_free(job);
        break;
    case JOB_HASH_NEW:
        job->type = JOB_W_INSERT_USER;
        if (job->status == JOB_STATUS_OK) queue_change(job);
        else finish_change(job, RC_INTERNAL_ERROR);
        break;
    case JOB_CHANGE_PASSWORD:
        job->type = JOB_W_PASSWORD;
        if (!conn) job_free(job);
        else if (job->status != JOB_STATUS_OK) finish_change(job, RC_INTERNAL_ERROR);
        else if (!job->ok) finish_change(job, RC_INVALID_CREDENTIALS);
        else queue_change(job);
        break;
    case JOB_W_PASSWORD:
    case JOB_W_INSERT_USER:
        saving = 0;
        if (job->status == JOB_STATUS_OK) {
            storage_commit(job->snapshot);
            job->snapshot = NULL;  /* storage sở hữu bản đã lưu */
            finish_change(job, RC_OK);
        } else {
            finish_change(job, RC_INTERNAL_ERROR);
        }
        save_next();
        break;
    default:
        job_free(job);
        break;
    }
}
