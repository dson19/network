#ifndef MATCH_H
#define MATCH_H

#include "team.h"

int match_start(Conn *c, Team *a, Team *b);
void cmd_match(Conn *c, const cJSON *req);
void match_presence(User *u, int replaced);
int match_timers(void);
void match_clear(void);

#endif
