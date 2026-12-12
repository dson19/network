#include "storage.h"
#include "protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct Account {
    int64_t id;
    char name[USERNAME_MAX + 1];
    uint8_t salt[SALT_LEN], hash[HASH_LEN];
    int iterations, admin, locked;
    struct Account *next;
} Account;

static Account *accounts;
static int64_t highest_id;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static char filename[PATH_MAX];
static int lock_fd = -1;
/* The report's four columns omit historical hash costs and access flags.
 * Key this auxiliary information by salt so an interrupted password rotation
 * cannot change the interpretation of the previous snapshot. */
static char metadata_path[PATH_MAX + 16];

static Account *by_id(int64_t id)
{
    for (Account *a = accounts; a; a = a->next)
        if (a->id == id) return a;
    return NULL;
}

int storage_user_find(const char *name, int64_t *id)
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

/* Keep historical attributes for non-default accounts. A row belongs to one
 * credential generation, so it is safe to publish it before accounts.txt. */
static int save_meta(const Account *a)
{
    if (a->iterations == 100000 && !a->admin && !a->locked) return 0;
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
        if (fprintf(out, "%" PRId64 "|%s|%d|%d|%d\n", a->id, salt, a->iterations,
                    a->admin, a->locked) < 0 || fflush(out) || fsync(fd)) ok = 0;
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
        int cost, admin, locked;
        char encoded[33], extra;
        uint8_t salt[SALT_LEN];
        if (sscanf(line, "%" SCNd64 "|%32[0-9a-f]|%d|%d|%d %c",
                   &id, encoded, &cost, &admin, &locked, &extra) != 5 ||
            unhex(salt, SALT_LEN, encoded) || cost < 1 ||
            (admin != 0 && admin != 1) || (locked != 0 && locked != 1)) {
            ok = 0;
            break;
        }
        Account *a = by_id(id);
        if (a && memcmp(salt, a->salt, SALT_LEN) == 0) {
            a->iterations = cost;
            a->admin = admin;
            a->locked = locked;
        }
    }
    if (ferror(f)) ok = 0;
    fclose(f);
    return ok ? 0 : -1;
}

static int snapshot(void)
{
    char tmp[PATH_MAX + 16];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", filename);
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "w");
    int ok = f != NULL;
    for (Account *a = accounts; ok && a; a = a->next) {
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

static int import_legacy(const char *path)
{
    if (access(path, F_OK) != 0) return errno == ENOENT ? 0 : -1;
    sqlite3 *db = NULL;
    sqlite3_stmt *st = NULL;
    int ok = sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(db, "SELECT id,username,pass_hash,salt,iterations,role,locked FROM users",
                           -1, &st, NULL) == SQLITE_OK;
    while (ok) {
        int rc = sqlite3_step(st);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) { ok = 0; break; }
        const char *name = (const char *)sqlite3_column_text(st, 1);
        const char *role = (const char *)sqlite3_column_text(st, 5);
        if (!name || !role || !proto_valid_username(name) ||
            sqlite3_column_bytes(st, 2) != HASH_LEN || sqlite3_column_bytes(st, 3) != SALT_LEN) {
            ok = 0;
            break;
        }
        Account a = {.id = sqlite3_column_int64(st, 0), .iterations = sqlite3_column_int(st, 4),
                     .admin = strcmp(role, "ADMIN") == 0, .locked = sqlite3_column_int(st, 6)};
        strcpy(a.name, name);
        memcpy(a.hash, sqlite3_column_blob(st, 2), HASH_LEN);
        memcpy(a.salt, sqlite3_column_blob(st, 3), SALT_LEN);
        ok = a.iterations > 0 && add(&a) == 0 && save_meta(&a) == 0;
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    return ok ? 0 : -1;
}

int storage_init(const char *path, const char *legacy)
{
    snprintf(filename, sizeof filename, "%s", path);
    char aux[PATH_MAX + 16];
    snprintf(aux, sizeof aux, "%s.lock", path);
    lock_fd = open(aux, O_CREAT | O_RDWR, 0600);
    if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB)) return -1;
    snprintf(metadata_path, sizeof metadata_path, "%s.meta", path);
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT && import_legacy(legacy) == 0 ? snapshot() : -1;
    int rc = load_text(f);
    fclose(f);
    return rc == 0 ? load_meta() : -1;
}

void storage_close(void)
{
    while (accounts) {
        Account *next = accounts->next;
        free(accounts);
        accounts = next;
    }
    if (lock_fd >= 0) close(lock_fd);
}

int storage_load_users(storage_user_cb cb, void *arg)
{
    for (Account *a = accounts; a; a = a->next)
        cb(a->id, a->name, a->admin ? "ADMIN" : "PLAYER", a->locked, arg);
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
    pthread_mutex_unlock(&mutex);
    return a ? STORAGE_OK : STORAGE_NOT_FOUND;
}

int storage_user_create(const char *name, const uint8_t hash[HASH_LEN], const uint8_t salt[SALT_LEN],
                        int cost, const char *role, int64_t *id)
{
    pthread_mutex_lock(&mutex);
    int rc = STORAGE_ERROR;
    if (storage_user_find(name, id) == STORAGE_OK) rc = STORAGE_CONSTRAINT;
    else if (highest_id < INT64_MAX) {
        Account a = {.id = highest_id + 1, .iterations = cost, .admin = strcmp(role, "ADMIN") == 0};
        snprintf(a.name, sizeof a.name, "%s", name);
        memcpy(a.hash, hash, HASH_LEN);
        memcpy(a.salt, salt, SALT_LEN);
        if (add(&a) == 0) {
            if (!save_meta(&a) && !snapshot()) {
                *id = a.id;
                rc = STORAGE_OK;
            } else {
                Account *failed = accounts;
                accounts = accounts->next;
                highest_id--;
                free(failed);
            }
        }
    }
    pthread_mutex_unlock(&mutex);
    return rc;
}

int storage_user_set_role(int64_t id, const char *role)
{
    Account *a = by_id(id);
    if (!a) return STORAGE_NOT_FOUND;
    a->admin = strcmp(role, "ADMIN") == 0;
    return save_meta(a) ? STORAGE_ERROR : STORAGE_OK;
}

int storage_change_password(int64_t id, const uint8_t *previous, const uint8_t *hash,
                            const uint8_t *salt, int cost)
{
    pthread_mutex_lock(&mutex);
    Account *a = by_id(id);
    int rc = STORAGE_CONSTRAINT;
    /* A second session may have changed the password during hashing. */
    if (a && auth_equal(a->hash, previous)) {
        Account old = *a;
        memcpy(a->hash, hash, HASH_LEN);
        memcpy(a->salt, salt, SALT_LEN);
        a->iterations = cost;
        rc = save_meta(a) || snapshot() ? STORAGE_ERROR : STORAGE_OK;
        if (rc != STORAGE_OK) *a = old;
    }
    pthread_mutex_unlock(&mutex);
    return rc;
}
