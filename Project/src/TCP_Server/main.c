#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cache.h"
#include "config.h"
#include "conn.h"
#include "log.h"
#include "session.h"
#include "storage.h"

static void usage(const char *prog)
{
    fprintf(stderr,
            "Usage: %s [-c config] [-p port]\n", prog);
}

/* Tạo thư mục cha của path nếu chưa có (1 cấp, ví dụ "data/" trong "data/accounts.txt"). */
static int ensure_parent_dir(const char *path)
{
    char dir[256];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash || slash == dir)
        return 0;
    *slash = '\0';
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "cannot create directory %s: %s\n", dir, strerror(errno));
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *config_path = NULL;
    int port_override = -1;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "-c") == 0 && v) {
            config_path = v;
            i++;
        } else if (strcmp(a, "-p") == 0 && v) {
            char *end;
            long p = strtol(v, &end, 10);
            if (*end != '\0' || p < 0 || p > 65535) {
                fprintf(stderr, "Invalid port: %s\n", v);
                return 1;
            }
            port_override = (int)p;
            i++;
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    Config cfg;
    config_defaults(&cfg);
    if (config_load(&cfg, config_path ? config_path : "server.conf", config_path != NULL) != 0)
        return 1;
    if (port_override >= 0)
        cfg.port = port_override;

    log_set_timezone();
    if (ensure_parent_dir(cfg.accounts_path) != 0 || ensure_parent_dir(cfg.log_path) != 0)
        return 1;

    if (storage_init(cfg.accounts_path) != 0) {
        fprintf(stderr, "Cannot load accounts from %s\n", cfg.accounts_path);
        return 1;
    }
    atexit(storage_close);

    cache_init();
    if (session_load_users(cfg.accounts_path) != 0) {
        cache_free();
        return 1;
    }

    /* Chặn SIGINT/SIGTERM ở mọi luồng; luồng chính nhận qua signalfd. */
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    signal(SIGPIPE, SIG_IGN);

    int rc = loop_run(&cfg);
    cache_free();
    printf("Server stopped.\n");
    return rc == 0 ? 0 : 1;
}
