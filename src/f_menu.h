// f_menu.h: The menus: everything between the title pages and a flight. That
// is the main menu, the enrol page, the campaign's pages, the armament page,
// head to head, and the debrief after a flight.
#ifndef RETAL_F_MENU_H
#define RETAL_F_MENU_H

#include <stdint.h>

enum MenuStatus {
  kMenuOk = 0,
  kMenuMissionFailed
};

// Runs the whole game after its title, until the player quits to DOS.
// LoadResidentArt must have been called.
enum MenuStatus RunMainMenuAndGame(void);

// Loads the art and the fonts that stay in memory until the program ends. The
// menus and the flight share them.
void LoadResidentArt(void);

// Asks the player for the disk that holds resource `selector` and waits for a
// key. It is a resource error handler (resource.h), so the load is tried again
// when it returns.
void PrintInsertDiskAndResumeLoading(uint16_t selector);

// Waits for a key, a mouse button or a joystick button, for at most `ticks`
// game ticks. A key or button that is already down when the wait starts does
// not count. The result is
//
//   the buttons                    for the joystick
//   kInputFromKeyboard + the key   for the keyboard
//   kInputFromMouse + the buttons  for the mouse
//   kWaitTimedOut                  when the time runs out
//
// A random number is drawn on every turn of the loop, so the time a player
// takes decides which numbers the game gets.
enum {
  kInputFromKeyboard = 0x0100,
  kInputFromMouse = 0x0200,
  kWaitTimedOut = 0xffff
};
uint16_t WaitKbOrJoystickNonSticky(uint16_t ticks);

#endif  // RETAL_F_MENU_H
