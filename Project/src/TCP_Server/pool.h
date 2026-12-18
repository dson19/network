#ifndef POOL_H
#define POOL_H

#include <stdint.h>

#include "auth.h"
#include "config.h"
#include "protocol.h"

/*
 * Thread pool (đọc tài khoản, băm mật khẩu) + 1 luồng ghi tài khoản và log.
 * Luồng chính đẩy Job vào hàng đợi; Job xong được đẩy sang hàng đợi kết quả
 * và luồng chính được đánh thức qua eventfd.
 */
typedef enum {
    /* chạy trên thread pool */
    JOB_VERIFY_LOGIN,     /* Kiểm tra mật khẩu đăng nhập */
    JOB_CHANGE_PASSWORD,
    JOB_HASH_NEW,         /* Băm mật khẩu đăng ký */
    /* chạy trên luồng ghi file */
    JOB_W_INSERT_USER,    /* Ghi danh sách có tài khoản mới */
    JOB_W_PASSWORD,
    JOB_W_LOG             /* Ghi log, không trả kết quả */
} JobType;

enum { JOB_STATUS_OK = 0, JOB_STATUS_ERROR = -1 };

typedef struct Job {
    JobType  type;
    int      fd;              /* kết nối đã gửi request */
    uint64_t conn_id;         /* để nhận ra fd đã bị cấp lại cho kết nối khác */

    int64_t  user_id;
    char     username[USERNAME_MAX + 1];
    char     pw[PASSWORD_MAX + 1];
    char     new_pw[PASSWORD_MAX + 1];
    uint8_t  previous[HASH_LEN];
    int      iterations;
    uint8_t  salt[SALT_LEN];
    uint8_t  hash[HASH_LEN];
    char    *text;            /* dòng log, đã có '\n' */

    int      status;          /* JOB_STATUS_* */
    int      ok;              /* kết quả so sánh mật khẩu */
    struct Account *snapshot;    /* bản chờ ghi, chuyển cho storage khi ghi thành công */

    struct Job *next;
} Job;

typedef struct {
    Job *head, *tail;
    int  len;
} JobQueue;

/* Bên gọi giữ mutex khi hàng đợi được chia sẻ giữa các luồng. */
void job_queue_push(JobQueue *queue, Job *job);
Job *job_queue_pop(JobQueue *queue);

/* Khởi động các luồng. *event_fd: fd để theo dõi bằng poll. */
int  pool_start(const Config *cfg, int *event_fd);

/* Đẩy việc sang thread pool. Trả về -1 nếu hàng đợi đầy (server quá tải). */
int  pool_submit_read(Job *job);

/* Đẩy việc sang luồng ghi file (giữ đúng thứ tự FIFO). */
void pool_submit_write(Job *job);

/* Lấy toàn bộ Job đã xong (danh sách nối qua ->next). */
Job *pool_take_results(void);

/* 1 nếu các luồng đang chạy (log chỉ được ghi khi đó). */
int  pool_running(void);

/* Dừng: bỏ việc đọc còn treo, chờ luồng ghi file ghi hết hàng đợi. */
void pool_stop(void);

Job *job_new(JobType type);
void job_free(Job *job);

#endif
