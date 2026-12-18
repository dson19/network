#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>

#include "auth.h"

enum { STORAGE_OK = 0, STORAGE_CONSTRAINT = 1, STORAGE_NOT_FOUND = 2, STORAGE_ERROR = -1 };

int storage_init(const char *accounts);
void storage_close(void);

typedef void (*storage_user_cb)(int64_t id, const char *username, int locked, void *arg);
int storage_load_users(storage_user_cb cb, void *arg);

int storage_user_get_credentials(int64_t user_id, uint8_t salt[SALT_LEN],
                                 uint8_t hash[HASH_LEN], int *iterations);

int storage_hash_matches(int64_t id, const uint8_t *hash);

typedef struct Account Account;

/* Main chuẩn bị và công bố danh sách. Writer chỉ đọc bản đang chờ ghi. */
int storage_prepare(Account **out, int64_t *id, const char *name, const uint8_t *previous,
                    const uint8_t *hash, const uint8_t *salt, int iterations);
int storage_save(const Account *pending);
void storage_commit(Account *pending);
void storage_discard(Account *pending);

#endif
