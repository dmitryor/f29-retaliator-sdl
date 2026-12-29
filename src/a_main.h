// a_main.h: The start of the program (a_main.c).
#ifndef RETAL_A_MAIN_H
#define RETAL_A_MAIN_H

#include <stdint.h>

#include "retal.h"

// Shows the title pages. First comes the logo of the publisher, Ocean. Then the
// title and the credits go round until a key is pressed, and two more pages
// lead to the menu. A key also cuts any page short. On the way this loads the
// artwork that stays in memory (LoadResidentArt), so the menu needs it to have
// run.
//
// A page that cannot be read goes to the resource error handler (resource.h).
void RunBootTitleSequence(void);

#endif  // RETAL_A_MAIN_H
