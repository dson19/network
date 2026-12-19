#include "storage.h"
#include "protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

struct Account {
    int64_t id;
    char name[USERNAME_MAX + 1];
    uint8_t salt[SALT_LEN], hash[HASH_LEN];
    int iterations, locked;
    struct Account *next;
};

static Account *accounts;
static int64_t highest_id;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static char filename[PATH_MAX];
static int lock_fd = -1;
/* Gắn số vòng băm và cờ khóa với salt. Nếu đổi mật khẩu bị gián đoạn,
 * metadata mới không làm thay đổi cách đọc bản tài khoản cũ. */
static char metadata_path[PATH_MAX + 16];

static Account *by_id(int64_t id)
{
    for (Account *a = accounts; a; a = a->next)
        if (a->id == id) return a;
    return NULL;
}

static int storage_user_find(const char *name, int64_t *id)
{
    for (Account *a = accounts; a; a = a->next)
        if (strcasecmp(name, a->name) == 0) {
            *id = a->id;
            return STORAGE_OK;
        }
    return STORAGE_NOT_FOUND;
}

static int add(const Account *value)
{
    int64_t unused;
    if (value->id < 1 || !proto_valid_username(value->name) || by_id(value->id) ||
        storage_user_find(value->name, &unused) == STORAGE_OK) return -1;
    Account *a = malloc(sizeof *a);
    if (!a) return -1;
    *a = *value;
    a->next = accounts;
    accounts = a;
    if (highest_id < a->id) highest_id = a->id;
    return 0;
}

static void hex(char *out, const uint8_t *bytes, size_t n)
{
    const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        *out++ = digits[bytes[i] >> 4];
        *out++ = digits[bytes[i] & 15];
    }
    *out = 0;
}

static int unhex(uint8_t *out, size_t n, const char *s)
{
    if (strlen(s) != n * 2 || strspn(s, "0123456789abcdefABCDEF") != n * 2) return -1;
    for (size_t i = 0; i < n; ++i) {
        char pair[] = {s[2*i], s[2*i+1], 0};
        out[i] = (uint8_t)strtol(pair, NULL, 16);
    }
    return 0;
}

/* Chỉ tài khoản có thông số khác mặc định mới cần thêm metadata. */
static int save_meta(const Account *a)
{
    if (a->iterations == 100000 && !a->locked) return 0;
    char tmp[sizeof metadata_path + 16];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", metadata_path);
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    FILE *out = fdopen(fd, "w");
    FILE *old = fopen(metadata_path, "r");
    int ok = out && (old || errno == ENOENT);
    if (old) {
        char buf[4096];
        size_t n;
        while (ok && (n = fread(buf, 1, sizeof buf, old)) > 0)
            ok = fwrite(buf, 1, n, out) == n;
        if (ferror(old)) ok = 0;
        fclose(old);
    }
    if (out) {
        char salt[2*SALT_LEN+1];
        hex(salt, a->salt, SALT_LEN);
        if (fprintf(out, "%" PRId64 "|%s|%d|%d\n", a->id, salt, a->iterations,
                    a->locked) < 0 || fflush(out) || fsync(fd)) ok = 0;
        if (fclose(out)) ok = 0;
    } else close(fd);
    if (ok && rename(tmp, metadata_path) == 0) return 0;
    unlink(tmp);
    return -1;
}

static int load_meta(void)
{
    FILE *f = fopen(metadata_path, "r");
    if (!f) return errno == ENOENT ? 0 : -1;
    char line[160];
    int ok = 1;
    while (fgets(line, sizeof line, f)) {
        int64_t id;
        int cost, locked;
        char encoded[33], extra;
        uint8_t salt[SALT_LEN];
        /* Dữ liệu cũ có thêm một cờ trước cờ khóa. */
        if ((sscanf(line, "%" SCNd64 "|%32[0-9a-f]|%d|%d %c",
                    &id, encoded, &cost, &locked, &extra) != 4 &&
             sscanf(line, "%" SCNd64 "|%32[0-9a-f]|%d|%*1[01]|%d %c",
                    &id, encoded, &cost, &locked, &extra) != 4) ||
            unhex(salt, SALT_LEN, encoded) || cost < 1 || (locked != 0 && locked != 1)) {
            ok = 0;
            break;
        }
        Account *a = by_id(id);
        if (a && memcmp(salt, a->salt, SALT_LEN) == 0) {
            a->iterations = cost;
            a->locked = locked;
        }
    }
    if (ferror(f)) ok = 0;
    fclose(f);
    return ok ? 0 : -1;
}

static int snapshot(const Account *head)
{
    char tmp[PATH_MAX + 16];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", filename);
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "w");
    int ok = f != NULL;
    for (const Account *a = head; ok && a; a = a->next) {
        char h[HASH_LEN*2+1], s[SALT_LEN*2+1];
        hex(h, a->hash, HASH_LEN);
        hex(s, a->salt, SALT_LEN);
        ok = fprintf(f, "%" PRId64 "|%s|%s|%s\n", a->id, a->name, h, s) > 0;
    }
    if (f) {
        if (fflush(f) || fsync(fd)) ok = 0;
        if (fclose(f)) ok = 0;
    } else close(fd);
    if (ok && rename(tmp, filename) == 0) return 0;
    unlink(tmp);
    return -1;
}

static int load_text(FILE *f)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    int rc = 0;
    while ((n = getline(&line, &cap, f)) >= 0) {
        Account a = {.iterations = 100000};
        if (memchr(line, 0, (size_t)n)) { rc = -1; break; }
        line[strcspn(line, "\r\n")] = 0;
        char *rest = line, *id = strsep(&rest, "|"), *name = strsep(&rest, "|");
        char *hash = strsep(&rest, "|"), *end;
        errno = 0;
        a.id = strtoll(id, &end, 10);
        if (errno || *end || !name || !proto_valid_username(name) || !rest ||
            unhex(a.hash, HASH_LEN, hash) || unhex(a.salt, SALT_LEN, rest)) { rc = -1; break; }
        strcpy(a.name, name);
        if (add(&a)) { rc = -1; break; }
    }
    free(line);
    return ferror(f) ? -1 : rc;
}

int storage_init(const char *path)
{
    snprintf(filename, sizeof filename, "%s", path);
    char aux[PATH_MAX + 16];
    snprintf(aux, sizeof aux, "%s.lock", path);
    lock_fd = open(aux, O_CREAT | O_RDWR, 0600);
    if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB)) return -1;
    snprintf(metadata_path, sizeof metadata_path, "%s.meta", path);
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT ? snapshot(NULL) : -1;
    int rc = load_text(f);
    fclose(f);
    return rc == 0 ? load_meta() : -1;
}

void storage_discard(Account *head)
{
    while (head) {
        Account *next = head->next;
        free(head);
        head = next;
    }
}

void storage_close(void)
{
    storage_discard(accounts);
    if (lock_fd >= 0) close(lock_fd);
}

int storage_load_users(storage_user_cb cb, void *arg)
{
    for (Account *a = accounts; a; a = a->next)
        cb(a->id, a->name, a->locked, arg);
    return STORAGE_OK;
}

int storage_user_get_credentials(int64_t id, uint8_t salt[SALT_LEN], uint8_t hash[HASH_LEN], int *cost)
{
    pthread_mutex_lock(&mutex);
    Account *a = by_id(id);
    if (a) {
        memcpy(salt, a->salt, SALT_LEN);
        memcpy(hash, a->hash, HASH_LEN);
        *cost = a->iterations;
    }
    int status = a ? STORAGE_OK : STORAGE_NOT_FOUND;
    pthread_mutex_unlock(&mutex);
    return status;
}

/* Luồng chính kiểm tra lại nếu mật khẩu đã đổi trong lúc worker băm. */
int storage_hash_matches(int64_t id, const uint8_t *hash)
{
    Account *current = by_id(id);
    return current && auth_equal(current->hash, hash);
}

/* Chỉ luồng chính tạo bản mới. Đặt tài khoản thay đổi ở đầu để writer
 * biết chính xác dòng metadata nào cần ghi. Danh sách cũ vẫn dùng cho LOGIN. */
int storage_prepare(Account **out, int64_t *id, const char *name, const uint8_t *previous,
                    const uint8_t *hash, const uint8_t *salt, int iterations)
{
    Account change = {0};
    if (*id == 0) {
        if (highest_id == INT64_MAX) return STORAGE_ERROR;
        change.id = highest_id + 1;
        strcpy(change.name, name);
    } else {
        Account *current = by_id(*id);
        if (!current || !auth_equal(current->hash, previous)) return STORAGE_CONSTRAINT;
        change = *current;
    }
    memcpy(change.hash, hash, HASH_LEN);
    memcpy(change.salt, salt, SALT_LEN);
    change.iterations = iterations;
    change.next = NULL;

    Account *head = malloc(sizeof *head);
    if (!head) return STORAGE_ERROR;
    *head = change;
    Account *tail = head;
    for (Account *a = accounts; a; a = a->next) {
        if (a->id == change.id) continue;
        tail->next = malloc(sizeof *a);
        if (!tail->next) {
            storage_discard(head);
            return STORAGE_ERROR;
        }
        tail = tail->next;
        *tail = *a;
        tail->next = NULL;
    }
    *id = change.id;
    *out = head;
    return STORAGE_OK;
}

int storage_save(const Account *pending)
{
    return save_meta(pending) || snapshot(pending) ? STORAGE_ERROR : STORAGE_OK;
}

void storage_commit(Account *pending)
{
    Account *old = accounts;
    pthread_mutex_lock(&mutex);
    accounts = pending;
    pthread_mutex_unlock(&mutex);
    if (pending->id > highest_id) highest_id = pending->id;
    storage_discard(old);
}
