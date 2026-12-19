#include "pool.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include "storage.h"

void job_queue_push(JobQueue *queue, Job *job)
{
    job->next = NULL;
    if (queue->tail)
        queue->tail->next = job;
    else
        queue->head = job;
    queue->tail = job;
    queue->len++;
}

Job *job_queue_pop(JobQueue *queue)
{
    Job *job = queue->head;
    if (job) {
        queue->head = job->next;
        if (!queue->head)
            queue->tail = NULL;
        queue->len--;
        job->next = NULL;
    }
    return job;
}

static pthread_mutex_t read_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  read_cv = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t write_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  write_cv = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t result_mu = PTHREAD_MUTEX_INITIALIZER;

static JobQueue read_queue, write_queue, result_queue;
static int read_q_max;
static int read_stopping;          /* bảo vệ bởi read_mu */
static int write_stopping;         /* bảo vệ bởi write_mu */

static pthread_t *workers;
static int n_workers;
static pthread_t writer;
static int result_fd = -1;
static int log_fd = -1;

/* Chỉ luồng chính khởi động, kiểm tra và dừng pool. */
static int running;

Job *job_new(JobType type)
{
    Job *job = calloc(1, sizeof *job);
    if (job)
        job->type = type;
    return job;
}

static void wipe_passwords(Job *job)
{
    auth_wipe(job->new_pw, sizeof job->new_pw);
    auth_wipe(job->pw, sizeof job->pw);
}

void job_free(Job *job)
{
    if (!job)
        return;
    wipe_passwords(job);
    storage_discard(job->snapshot);
    free(job->text);
    free(job);
}

static void push_result(Job *job)
{
    wipe_passwords(job);  /* Luồng chính chỉ cần kết quả xác thực. */
    pthread_mutex_lock(&result_mu);
    job_queue_push(&result_queue, job);
    pthread_mutex_unlock(&result_mu);
    uint64_t one = 1;
    while (write(result_fd, &one, sizeof one) < 0 && errno == EINTR)
        ;
}

/* ---------------------------- thread pool ---------------------------- */

static void verify_password(Job *job)
{
    uint8_t salt[SALT_LEN] = {0}, stored[HASH_LEN] = {0}, computed[HASH_LEN];
    int iterations = job->iterations;
    int found = 0;

    if (job->user_id > 0) {
        int status = storage_user_get_credentials(job->user_id, salt, stored, &iterations);
        if (status == STORAGE_ERROR) {
            job->status = JOB_STATUS_ERROR;
            return;
        }
        found = status == STORAGE_OK;
    }
    /* Vẫn băm khi tài khoản không tồn tại để thời gian trả lời như nhau. */
    if (auth_hash(job->pw, salt, iterations, computed) != 0) {
        job->status = JOB_STATUS_ERROR;
        return;
    }
    job->ok = found && auth_equal(computed, stored);
    if (job->ok) memcpy(job->previous, stored, HASH_LEN);
    job->status = JOB_STATUS_OK;
}

static void hash_password(Job *job, const char *password)
{
    if (auth_new_salt(job->salt) != 0 || auth_hash(password, job->salt, job->iterations, job->hash) != 0)
        job->status = JOB_STATUS_ERROR;
    else
        job->status = JOB_STATUS_OK;
}

static void *worker_main(void *arg)
{
    (void)arg;

    for (;;) {
        pthread_mutex_lock(&read_mu);
        while (!read_queue.head && !read_stopping)
            pthread_cond_wait(&read_cv, &read_mu);
        if (read_stopping) {
            pthread_mutex_unlock(&read_mu);
            break;
        }
        Job *job = job_queue_pop(&read_queue);
        pthread_mutex_unlock(&read_mu);

        switch (job->type) {
        case JOB_VERIFY_LOGIN:
            verify_password(job);
            break;
        case JOB_CHANGE_PASSWORD:
            verify_password(job);
            if (job->ok) hash_password(job, job->new_pw);
            break;
        case JOB_HASH_NEW:
            hash_password(job, job->pw);
            break;
        default:
            job->status = JOB_STATUS_ERROR;
            break;
        }
        push_result(job);
    }
    return NULL;
}

/* ------------------------------ luồng ghi file ------------------------------ */

static void write_log_text(const char *text)
{
    if (log_fd < 0 || !text)
        return;
    size_t n = strlen(text), off = 0;
    while (off < n) {
        ssize_t w = write(log_fd, text + off, n - off);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0) {
            fprintf(stderr, "cannot write server log: %s\n", w < 0 ? strerror(errno) : "short write");
            return;
        }
        off += (size_t)w;
    }
}

static void *writer_main(void *arg)
{
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&write_mu);
        while (!write_queue.head && !write_stopping)
            pthread_cond_wait(&write_cv, &write_mu);
        Job *job = job_queue_pop(&write_queue);
        pthread_mutex_unlock(&write_mu);
        if (!job)
            break;                         /* stopping và đã ghi hết */

        if (job->type == JOB_W_LOG) {
            write_log_text(job->text);
            job_free(job);
            continue;
        }

        job->status = storage_save(job->snapshot) == STORAGE_OK ? JOB_STATUS_OK : JOB_STATUS_ERROR;
        push_result(job);
    }
    return NULL;
}

/* ------------------------------- API ------------------------------- */

int pool_start(const Config *cfg, int *event_fd)
{
    read_q_max = cfg->job_queue_max;
    read_stopping = write_stopping = 0;

    result_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (result_fd < 0) {
        perror("eventfd");
        return -1;
    }
    log_fd = open(cfg->log_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (log_fd < 0) {
        fprintf(stderr, "cannot open log file %s: %s\n", cfg->log_path, strerror(errno));
        return -1;
    }

    n_workers = cfg->read_workers;
    workers = calloc((size_t)n_workers, sizeof *workers);
    if (!workers)
        return -1;
    for (int i = 0; i < n_workers; i++)
        if (pthread_create(&workers[i], NULL, worker_main, NULL) != 0)
            return -1;
    if (pthread_create(&writer, NULL, writer_main, NULL) != 0)
        return -1;

    running = 1;
    *event_fd = result_fd;
    return 0;
}

int pool_submit_read(Job *job)
{
    pthread_mutex_lock(&read_mu);
    if (read_queue.len >= read_q_max) {
        pthread_mutex_unlock(&read_mu);
        return -1;
    }
    job_queue_push(&read_queue, job);
    pthread_cond_signal(&read_cv);
    pthread_mutex_unlock(&read_mu);
    return 0;
}

void pool_submit_write(Job *job)
{
    pthread_mutex_lock(&write_mu);
    job_queue_push(&write_queue, job);
    pthread_cond_signal(&write_cv);
    pthread_mutex_unlock(&write_mu);
}

Job *pool_take_results(void)
{
    pthread_mutex_lock(&result_mu);
    Job *all = result_queue.head;
    result_queue.head = result_queue.tail = NULL;
    result_queue.len = 0;
    pthread_mutex_unlock(&result_mu);
    return all;
}

int pool_running(void)
{
    return running;
}

void pool_stop(void)
{
    if (!running)
        return;

    pthread_mutex_lock(&read_mu);
    read_stopping = 1;
    pthread_cond_broadcast(&read_cv);
    pthread_mutex_unlock(&read_mu);
    for (int i = 0; i < n_workers; i++)
        pthread_join(workers[i], NULL);

    pthread_mutex_lock(&write_mu);
    write_stopping = 1;
    pthread_cond_broadcast(&write_cv);
    pthread_mutex_unlock(&write_mu);
    pthread_join(writer, NULL);            /* writer chỉ thoát khi hàng đợi đã trống */
    running = 0;

    Job *job;
    while ((job = job_queue_pop(&read_queue)) != NULL)
        job_free(job);
    Job *result = pool_take_results();
    while (result) {
        Job *next = result->next;
        job_free(result);
        result = next;
    }
    free(workers);
    workers = NULL;
    if (log_fd >= 0)
        close(log_fd);
    if (result_fd >= 0)
        close(result_fd);
    log_fd = result_fd = -1;
}
