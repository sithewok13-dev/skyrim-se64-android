/* First-start setup of the run folder (Added, iOS): see ios_game_setup.c. */
#ifndef SE64_IOS_GAME_SETUP_H
#define SE64_IOS_GAME_SETUP_H
#include <stddef.h>
/* In the run folder (the current directory). 0: ready; 1: something is
 * missing, msg holds plain words for the player. */
int se64_ios_game_setup(char *msg, size_t cap);
#endif
