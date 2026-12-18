#ifndef TEAM_H
#define TEAM_H

#include "cache.h"
#include "dispatch.h"

#define TEAM_CAPACITY 3
#define TEAM_NAME_MAX 30

typedef struct Team {
    int id, size;
    char name[TEAM_NAME_MAX * 4 + 1];  /* UTF-8, tối đa 4 byte mỗi ký tự */
    User *members[TEAM_CAPACITY], *captain;
    struct Match *match;
    struct Team *next;
} Team;

typedef struct {
    cJSON *data;
    int offset, count;
    size_t remaining;
    int error;
} TeamPage;

Team *team_find(int id);
cJSON *player(User *user);
cJSON *team_identity(User *user);
cJSON *team_info(Team *team);
void team_online(User *user, int replaced);
void team_offline(User *user);
void team_clear(void);
void team_cleanup(Team *team);
void team_clear_requests(Team *team);

void cmd_team(Conn *conn, const cJSON *request);
void cmd_list(Conn *conn, const cJSON *request);
/* Nhận quyền sở hữu row. Trả 0 khi hết chỗ hoặc có lỗi. */
int team_page_append(TeamPage *page, cJSON *array, cJSON *row);

#endif
