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
// Tạo Job kèm fd và ID của lần kết nối để main kiểm tra khi worker trả kết quả.
static Job *job_for(Conn *conn, JobType type)
{
    Job *job = job_new(type);
    if (job) {
        job->fd = conn->fd;
        job->conn_id = conn->id;  // ID ngăn gán kết quả cho người mới dùng lại fd.
        job->iterations = server_config()->pbkdf2_iterations;
    }
    return job;
}
// Chép chuỗi có giới hạn từ request sang Job vì Job có thể tồn tại lâu hơn cây JSON.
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
        if (conn->user->conn == conn) {  // Khi B thay A, gỡ A không được làm B thành offline.
            conn->user->conn = NULL;
            team_offline(conn->user);
        }
        conn->user = NULL;
    }
    if (conn->state == CS_LOGGED_IN)
        conn->state = CS_CONNECTED;
}
// Gỡ phiên khi socket đã đóng để tài khoản không còn trỏ tới Conn sắp bị giải phóng.
void session_on_close(Conn *conn)
{
    detach(conn);
}
// Gửi FORCE_LOGOUT kèm lý do rồi gỡ phiên. Bên gọi quyết định lúc đóng socket.
void session_force_logout(Conn *conn, const char *reason)
{
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "reason", reason);
    send_event(conn, "FORCE_LOGOUT", data);
    detach(conn);
}

/* ------------------------------ nạp từ file ------------------------------ */
// Callback tạo một User trong cache và tăng bộ đếm nếu thêm thành công.
static void load_one(int64_t id, const char *username, int locked, void *arg)
{
    int *count = arg;  // arg chính là địa chỉ bộ đếm do session_load_users truyền xuống.
    if (cache_add(id, username, locked))
        (*count)++;
}
// Duyệt các Account đã nạp vào RAM để lập bảng tra username lúc khởi động.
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
// Kiểm tra thông tin, giữ chỗ username rồi giao worker băm mật khẩu.
void cmd_register(Conn *conn, const cJSON *request)
{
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
    user->pending = 1;  // Tên đã có trong cache nhưng chưa được phép đăng nhập.
    copy_str(job->username, sizeof job->username, name);
    copy_str(job->pw, sizeof job->pw, pw);
    if (pool_submit_read(job) != 0) {
        cache_remove(user);  // Nhả tên để client có thể đăng ký lại.
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn_set_busy(conn, 1);  // Chỉ trả thành công sau khi writer lưu tài khoản. Đăng ký chưa tạo phiên đăng nhập.
}
// Giao việc xác thực cho worker và tạm dừng các lệnh tiếp theo trên cùng kết nối.
void cmd_login(Conn *conn, const cJSON *request)
{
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
    // Tạo Job xác minh mật khẩu, dùng ID từ cache nếu tên tồn tại và không bị giữ chỗ.
    Job *job = job_for(conn, JOB_VERIFY_LOGIN);
    if (!job) {
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    /* Tên sai định dạng hoặc không tồn tại: vẫn cho pool băm thử (user_id = 0)
     * rồi trả 3003, để thời gian trả lời không lộ tên nào có tồn tại. */
    User *user = proto_valid_username(name) ? cache_find(name) : NULL;
    job->user_id = (user && !user->pending) ? user->id : 0;  // Tài khoản giữ chỗ hoặc thiếu dùng ID 0 để không xác thực thành công.
    copy_str(job->username, sizeof job->username, user ? user->username : "");
    copy_str(job->pw, sizeof job->pw, pw);
    if (pool_submit_read(job) != 0) {
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn->state = CS_AUTH_PENDING;
    conn_set_busy(conn, 1);  // Khi kết quả quay về, finish_login mới quyết định có cấp phiên hay không.
}
// Lấy tài khoản từ phiên hiện tại, xác minh mật khẩu cũ rồi tạo hash cho mật khẩu mới.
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
    job->user_id = conn->user->id;  // Dùng ID từ phiên đã xác thực, không lấy ID tùy ý từ JSON.
    copy_str(job->pw, sizeof job->pw, old);
    copy_str(job->new_pw, sizeof job->new_pw, next);
    if (pool_submit_read(job) != 0) {
        job_free(job);
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    conn_set_busy(conn, 1);
}
// Kết thúc phiên nhưng giữ nguyên socket TCP để client có thể đăng nhập lại.
void cmd_logout(Conn *conn, const cJSON *request)
{
    (void)request;
    respond(conn, RC_OK, NULL, NULL);         /* ghi log khi vẫn còn biết tên người dùng */
    detach(conn);
}

/* ------------------------- kết quả từ pool/writer ------------------------- */
// Kiểm tra kết quả LOGIN còn hợp lệ trước khi gắn phiên mới.
static void finish_login(Conn *conn, Job *job)
{
    conn->state = CS_CONNECTED;
    if (job->status != JOB_STATUS_OK) {
        respond(conn, RC_INTERNAL_ERROR, NULL, NULL);
        return;
    }
    User *user = job->ok ? cache_find(job->username) : NULL;
    if (!user || user->pending || user->id != job->user_id || user->locked ||
        !storage_hash_matches(user->id, job->previous)) {  // Mật khẩu có thể đã đổi trong lúc worker tính toán.
        respond(conn, RC_INVALID_CREDENTIALS, NULL, NULL);
        return;
    }

    Conn *old = user->conn;  // Ghi nhớ phiên hiện tại trước khi attach ghi đè liên kết.
    /* Log LOGIN dùng danh tính trước request. Chỉ thay phiên nếu gửi được. */
    respond(conn, RC_OK, NULL, team_identity(user));
    if (conn->state == CS_CLOSING)  // send có thể khiến kết nối mới bị đóng vì lỗi.
        return;  // Nếu gửi phản hồi làm socket mới bị đóng, giữ nguyên phiên cũ.
    attach(conn, user);  // Gắn phiên mới trước khi gỡ phiên cũ.
    team_online(user, old != NULL);
    if (old) {
        session_force_logout(old, "REPLACED");
        conn_close(old, "replaced");
    }
}

/* Chỉ luồng chính dùng hàng đợi này. Mỗi lần chỉ có một bản đang ghi. */
static JobQueue pending_changes;
static int saving;
// Cho vòng shutdown biết còn snapshot đang chờ writer ghi xong hay không.
int session_saving(void)
{
    return saving;
}
// Kết thúc thao tác đăng ký hoặc đổi mật khẩu, cập nhật cache và phản hồi nếu client còn đó.
static void finish_change(Job *job, int code)
{
    Conn *conn = conn_find(job->fd, job->conn_id);  // Kiểm tra lại fd và ID vì ghi file có thể mất thời gian.
    cJSON *data = NULL;
    if (job->type == JOB_W_INSERT_USER) {
        User *user = cache_find(job->username);  /* đã giữ chỗ từ cmd_register */
        if (code == RC_OK) {
            user->id = job->user_id;
            user->pending = 0;  // Từ giờ LOGIN được phép xác thực tên này.
            if (conn) data = team_identity(user);
        } else {
            cache_remove(user);  // Lưu thất bại thì cho phép đăng ký tên đó lần nữa.
        }
    }
    if (conn) {
        respond(conn, code, NULL, data);
        conn_set_busy(conn, 0);  // Xử lý tiếp các dòng còn lại của chính client này.
    }
    job_free(job);
}
// Chuẩn bị từng snapshot từ bản đã commit gần nhất để hai lần ghi không làm mất dữ liệu của nhau.
static void save_next(void)
{
    if (saving) return;  // Đợi bản trước commit để tránh lấy bản gốc quá cũ.
    Job *job;
    while ((job = job_queue_pop(&pending_changes)) != NULL) {
        int rc = storage_prepare(&job->snapshot, &job->user_id, job->username, job->previous,  // Tạo bản riêng và đối chiếu hash trước đó nếu đang đổi mật khẩu.
                                 job->hash, job->salt, job->iterations);
        if (rc != STORAGE_OK) {
            finish_change(job, rc == STORAGE_CONSTRAINT ? RC_INVALID_CREDENTIALS : RC_INTERNAL_ERROR);
            continue;
        }
        saving = 1;
        pool_submit_write(job);
        return;  // Chỉ lấy Job tiếp sau khi nhận kết quả ghi.
    }
}
// Xếp thay đổi vào hàng đợi riêng của main và bắt đầu ghi nếu chưa có snapshot nào đang ghi.
static void queue_change(Job *job)
{
    job_queue_push(&pending_changes, job);
    save_next();
}
// Tiếp nhận Job hoàn thành từ worker hoặc writer và chọn bước tiếp theo theo loại Job.
void session_on_result(Job *job)
{
    Conn *conn = conn_find(job->fd, job->conn_id);
    switch (job->type) {  // Một Job có thể đi từ băm sang ghi file trước khi được giải phóng.
    case JOB_VERIFY_LOGIN:
        if (conn) {
            finish_login(conn, job);
            conn_set_busy(conn, 0);
        }
        job_free(job);
        break;
    case JOB_HASH_NEW:
        job->type = JOB_W_INSERT_USER;  // Tái sử dụng Job để giữ tên, hash và salt qua bước ghi.
        if (job->status == JOB_STATUS_OK) queue_change(job);
        else finish_change(job, RC_INTERNAL_ERROR);
        break;
    case JOB_CHANGE_PASSWORD:
        job->type = JOB_W_PASSWORD;
        if (!conn) job_free(job);  // Hủy đổi mật khẩu nếu mất kết nối trước bước này.
        else if (job->status != JOB_STATUS_OK) finish_change(job, RC_INTERNAL_ERROR);
        else if (!job->ok) finish_change(job, RC_INVALID_CREDENTIALS);
        else queue_change(job);
        break;
    case JOB_W_PASSWORD:
    case JOB_W_INSERT_USER:
        saving = 0;
        if (job->status == JOB_STATUS_OK) {
            storage_commit(job->snapshot);  // Đổi danh sách hiện hành trong RAM sau khi lưu thành công.
            job->snapshot = NULL;  /* storage sở hữu bản đã lưu */
            finish_change(job, RC_OK);
        } else {
            finish_change(job, RC_INTERNAL_ERROR);
        }
        save_next();  // Tiếp tục queue cả khi lần ghi trước thất bại.
        break;
    default:
        job_free(job);
        break;
    }
}
