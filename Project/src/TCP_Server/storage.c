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
// Tìm Account theo ID trong danh sách hiện hành. Con trỏ chỉ dùng khi bản này còn hiệu lực.
static Account *by_id(int64_t id)
{
    for (Account *a = accounts; a; a = a->next)
        if (a->id == id) return a;
    return NULL;
}
// Tra tên không phân biệt hoa thường và trả ID qua tham số đầu ra nếu tìm thấy.
static int storage_user_find(const char *name, int64_t *id)
{
    for (Account *a = accounts; a; a = a->next)
        if (strcasecmp(name, a->name) == 0) {
            *id = a->id;
            return STORAGE_OK;
        }
    return STORAGE_NOT_FOUND;
}

// Kiểm tra ID và tên không trùng trước khi thêm bản ghi từ file vào danh sách trong RAM.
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
// Chuyển mỗi byte nhị phân thành hai chữ số hex để lưu hash và salt trong file văn bản.
static void hex(char *out, const uint8_t *bytes, size_t n)
{
    const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        *out++ = digits[bytes[i] >> 4];  // Dịch phải bốn bit lấy nửa cao rồi tiến con trỏ đích.
        *out++ = digits[bytes[i] & 15];  // Mặt nạ 15 giữ nửa thấp.
    }
    *out = 0;
}
// Kiểm tra độ dài và ký tự rồi giải mã từng cặp hex thành một byte.
static int unhex(uint8_t *out, size_t n, const char *s)
{
    if (strlen(s) != n * 2 || strspn(s, "0123456789abcdefABCDEF") != n * 2) return -1;  // Yêu cầu đúng hai chữ số hex cho mỗi byte đầu ra.
    for (size_t i = 0; i < n; ++i) {
        char pair[] = {s[2*i], s[2*i+1], 0};
        out[i] = (uint8_t)strtol(pair, NULL, 16);
    }
    return 0;
}

/* Chỉ tài khoản có thông số khác mặc định mới cần thêm metadata. */
static int save_meta(const Account *a)
{
    if (a->iterations == 100000 && !a->locked) return 0;  // Không cần ghi metadata khi dùng cấu hình gốc và không bị khóa.
    char tmp[sizeof metadata_path + 16];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", metadata_path);
    int fd = mkstemp(tmp);
    if (fd < 0) return -1;
    FILE *out = fdopen(fd, "w");
    FILE *old = fopen(metadata_path, "r");
    int ok = out && (old || errno == ENOENT);  // Chưa có file cũ thì có thể tạo mới, lỗi đọc khác phải báo hỏng.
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
    if (ok && rename(tmp, metadata_path) == 0) return 0;  // Chỉ đổi tên nếu mọi bước ghi đều thành công.
    unlink(tmp);
    return -1;
}
// Khôi phục số vòng băm và trạng thái khóa từ file phụ nếu ID và salt cùng khớp.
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
        if ((sscanf(line, "%" SCNd64 "|%32[0-9a-f]|%d|%d %c",  // Thử định dạng hiện tại với bốn trường.
                    &id, encoded, &cost, &locked, &extra) != 4 &&
             sscanf(line, "%" SCNd64 "|%32[0-9a-f]|%d|%*1[01]|%d %c",
                    &id, encoded, &cost, &locked, &extra) != 4) ||
            unhex(salt, SALT_LEN, encoded) || cost < 1 || (locked != 0 && locked != 1)) {
            ok = 0;
            break;
        }
        Account *a = by_id(id);
        if (a && memcmp(salt, a->salt, SALT_LEN) == 0) {  // Chỉ áp dụng metadata cùng salt để tránh dùng thông số mật khẩu cũ.
            a->iterations = cost;
            a->locked = locked;
        }
    }
    if (ferror(f)) ok = 0;
    fclose(f);
    return ok ? 0 : -1;
}
// Ghi toàn bộ danh sách vào file tạm cùng thư mục rồi đổi tên thay file chính.
static int snapshot(const Account *head)
{
    char tmp[PATH_MAX + 16];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", filename);
    int fd = mkstemp(tmp);  // Không mở file chính bằng chế độ xóa trắng.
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
        if (fflush(f) || fsync(fd)) ok = 0;  // fflush chuyển từ stdio xuống kernel, fsync yêu cầu đồng bộ file.
        if (fclose(f)) ok = 0;
    } else close(fd);
    if (ok && rename(tmp, filename) == 0) return 0;  // Đổi tên nguyên tử thay cho việc ghi đè từng dòng file chính.
    unlink(tmp);
    return -1;  // Nếu ghi không trọn vẹn, bỏ file tạm để giữ lại dữ liệu cũ.
}

//đọc từng dòng từ file, tách các trường theo '|', kiểm tra hợp lệ, thêm vào danh sách linked list
static int load_text(FILE *f)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    int rc = 0;
    while ((n = getline(&line, &cap, f)) >= 0) {
        Account a = {.iterations = 100000};
        if (memchr(line, 0, (size_t)n)) { rc = -1; break; }  // Từ chối NUL nằm giữa dòng để các hàm chuỗi không đọc thiếu.
        line[strcspn(line, "\r\n")] = 0; // bỏ ký tự xuống dòng
        char *rest = line, *id = strsep(&rest, "|"), *name = strsep(&rest, "|");  // strsep thay dấu phân cách bằng NUL và đẩy rest tới trường sau.
        char *hash = strsep(&rest, "|"), *end; // tách chuỗi theo '|', end dùng cho strtol
        errno = 0;
        a.id = strtoll(id, &end, 10);  // Đọc số dài 64 bit và giữ vị trí ký tự đầu tiên chưa dùng.
        
        if (errno || *end || !name || !proto_valid_username(name) || !rest ||
            unhex(a.hash, HASH_LEN, hash) || unhex(a.salt, SALT_LEN, rest)) { rc = -1; break; } //kiểm tra tên, unhex hash và salt từ hex về byte
        strcpy(a.name, name);
        if (add(&a)) { rc = -1; break; }
    }
    free(line);
    return ferror(f) ? -1 : rc;
}
// Giữ khóa độc quyền trên file .lock trong suốt phiên chạy, sau đó nạp tài khoản và metadata.
int storage_init(const char *path)
{
    snprintf(filename, sizeof filename, "%s", path);
    char aux[PATH_MAX + 16]; // chuỗi chứa tên file tạm thời cho khóa
    snprintf(aux, sizeof aux, "%s.lock", path);  // Khóa file riêng để việc rename file dữ liệu không thay đối tượng khóa.
    lock_fd = open(aux, O_CREAT | O_RDWR, 0600);
    if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB)) return -1; //tránh 2 luồng cùng đọc/ghi
    snprintf(metadata_path, sizeof metadata_path, "%s.meta", path);
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT ? snapshot(NULL) : -1; //chưa có file, ghi ra 1 bản trống
    int rc = load_text(f);
    fclose(f);
    return rc == 0 ? load_meta() : -1;
}
// Giải phóng một danh sách Account, kể cả bản sao mới chỉ được tạo một phần.
void storage_discard(Account *head)
{
    while (head) {
        Account *next = head->next;
        free(head);
        head = next;
    }
}
// Dọn danh sách hiện hành và đóng fd giữ khóa khi server thoát.
void storage_close(void)
{
    storage_discard(accounts);
    if (lock_fd >= 0) close(lock_fd);
}
// Gọi callback cho từng tài khoản để session tạo User mà không cần đọc hash mật khẩu.
int storage_load_users(storage_user_cb cb, void *arg)
{
    for (Account *a = accounts; a; a = a->next)
        cb(a->id, a->name, a->locked, arg);
    return STORAGE_OK;
}
// Sao chép salt, hash và số vòng cho worker dưới mutex. Worker băm sau khi đã nhả khóa.
int storage_user_get_credentials(int64_t id, uint8_t salt[SALT_LEN], uint8_t hash[HASH_LEN], int *cost)
{
    pthread_mutex_lock(&mutex);  // Chặn main đổi danh sách trong lúc worker sao chép.
    Account *a = by_id(id);
    if (a) {
        memcpy(salt, a->salt, SALT_LEN);
        memcpy(hash, a->hash, HASH_LEN);
        *cost = a->iterations;
    }
    int status = a ? STORAGE_OK : STORAGE_NOT_FOUND;
    pthread_mutex_unlock(&mutex);  // Không giữ mutex suốt phép PBKDF2 tốn CPU.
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
        if (!current || !auth_equal(current->hash, previous)) return STORAGE_CONSTRAINT;  // Không cho kết quả xác thực cũ ghi đè thay đổi mới hơn.
        change = *current;
    }
    memcpy(change.hash, hash, HASH_LEN);
    memcpy(change.salt, salt, SALT_LEN);
    change.iterations = iterations;
    change.next = NULL;  // Không để snapshot nối vào danh sách đang hoạt động.

    Account *head = malloc(sizeof *head);
    if (!head) return STORAGE_ERROR;
    *head = change;
    Account *tail = head;
    for (Account *a = accounts; a; a = a->next) {
        if (a->id == change.id) continue;  // Bỏ bản cũ của ID vừa thay để mỗi ID chỉ có một dòng.
        tail->next = malloc(sizeof *a);
        if (!tail->next) {
            storage_discard(head);
            return STORAGE_ERROR;
        }
        tail = tail->next;
        *tail = *a;
        tail->next = NULL;  // Ngắt liên kết cũ để hai danh sách độc lập.
    }
    *id = change.id;
    *out = head;  // Trả đầu snapshot cho bên gọi quản lý vòng đời.
    return STORAGE_OK;
}
// Writer ghi metadata trước rồi mới thay file chính. Main sẽ nhận kết quả để quyết định commit.
int storage_save(const Account *pending)
{
    return save_meta(pending) || snapshot(pending) ? STORAGE_ERROR : STORAGE_OK;
}
// Công bố danh sách đã lưu cho các lần LOGIN tiếp theo rồi thu hồi bản cũ.
void storage_commit(Account *pending)
{
    Account *old = accounts;
    pthread_mutex_lock(&mutex);
    accounts = pending;  // Từ đây truy vấn tiếp theo sẽ dùng bản vừa lưu.
    pthread_mutex_unlock(&mutex);
    if (pending->id > highest_id) highest_id = pending->id;
    storage_discard(old);  // Worker chỉ giữ bản sao dữ liệu nên có thể thu hồi các nút cũ.
}
