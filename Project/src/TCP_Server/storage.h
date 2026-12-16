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
int storage_user_create(const char *username, const uint8_t hash[HASH_LEN],
                        const uint8_t salt[SALT_LEN], int iterations,
                        int64_t *out_id);
int storage_change_password(int64_t id, const uint8_t *previous, const uint8_t *hash,
                            const uint8_t *salt, int cost);

#endif
