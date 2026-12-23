#include "auth.h"

#include <string.h>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
// Dùng PBKDF2-HMAC-SHA256 với salt và số vòng đã cho để tạo hash trong out.
int auth_hash(const char *password, const uint8_t salt[SALT_LEN], int iterations,
              uint8_t out[HASH_LEN])
{
    int ok = PKCS5_PBKDF2_HMAC(password, (int)strlen(password), salt, SALT_LEN,  // Khi đăng nhập phải dùng lại đúng salt và số vòng đã lưu lúc đặt mật khẩu.
                               iterations, EVP_sha256(), HASH_LEN, out);
    return ok == 1 ? 0 : -1;  // Đổi quy ước thành công của OpenSSL sang 0 theo API nội bộ.
}
// Tạo salt ngẫu nhiên riêng cho mỗi lần đăng ký hoặc đổi mật khẩu.
int auth_new_salt(uint8_t salt[SALT_LEN])
{
    return RAND_bytes(salt, SALT_LEN) == 1 ? 0 : -1;
}
// So sánh hai hash nhị phân trong thời gian không phụ thuộc vị trí byte khác nhau.
int auth_equal(const uint8_t a[HASH_LEN], const uint8_t b[HASH_LEN])
{
    return CRYPTO_memcmp(a, b, HASH_LEN) == 0;  // So sánh đủ HASH_LEN byte nhị phân, kể cả khi có byte 0.
}
// Xóa dữ liệu nhạy cảm trong vùng nhớ trước khi trả lại cho bộ cấp phát.
void auth_wipe(void *p, unsigned long n)
{
    OPENSSL_cleanse(p, n);
}
