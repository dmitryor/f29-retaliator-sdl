// f_comms.h: The head-to-head page, where two players link their computers,
// chat, and start a match against each other.
#ifndef RETAL_F_COMMS_H
#define RETAL_F_COMMS_H

#include "f_menu.h"

// Runs the head-to-head page, and every match started from it, until the
// player leaves it with F7.
enum MenuStatus RunHeadToHeadMenu(void);

#endif  // RETAL_F_COMMS_H
