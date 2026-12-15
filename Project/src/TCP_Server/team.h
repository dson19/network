#ifndef TEAM_H
#define TEAM_H

#include "cache.h"
#include "dispatch.h"

typedef struct Team {
    int id, size;
    char name[121];
    User *members[3], *captain;
    struct Match *match;
    struct Team *next;
} Team;

cJSON *player(User *u);
cJSON *team_identity(User *u);
void team_online(User *u, int replaced);
void team_offline(User *u);
void team_clear(void);
void cmd_team(Conn *c, const cJSON *req);
void team_cleanup(Team *t);

#endif
