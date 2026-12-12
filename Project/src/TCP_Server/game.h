#ifndef GAME_H
#define GAME_H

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
cJSON *game_identity(User *u);
void game_online(User *u, int replaced);
void game_offline(User *u);
void game_clear(void);
void cmd_game(Conn *c, const cJSON *req);
void team_cleanup(Team *t);

int match_start(Conn *c, Team *a, Team *b);
int match_command(Conn *c, const cJSON *req, int attack);
void match_presence(User *u, int replaced);
int match_timers(void);
void match_clear(void);

#endif
