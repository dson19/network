#ifndef CHALLENGE_H
#define CHALLENGE_H

#include "team.h"

void cmd_challenge(Conn *conn, const cJSON *request);
void challenge_cancel_all(Team *team);
void challenge_list(Team *team, TeamPage *page);

#endif
