// s_link.h: Head to head in flight: two machines joined by a serial cable, each
// flying one aircraft in the same world.
//
// The two take turns to send a packet, with where the sender's aircraft and
// missiles are, and the receiver shows them. Besides shooting at each other,
// the players race to destroy the same targets, five to a match. Each side
// counts its own hits and learns the other's from the packets. What a packet
// holds is in s_link.c.
//
// Both machines must load the same scene in the same way, because they name an
// object that was hit by its Entity's address.
#ifndef RETAL_S_LINK_H
#define RETAL_S_LINK_H

#include <stdint.h>

enum {
  kHeadToHeadTargetsPerMatch = 5,
  kHeadToHeadTargetSetCount = 15
};

// The state of the match.
typedef struct HeadToHeadState {
  // Which of the fifteen sets of targets is in use, 0 to 14, as agreed when the
  // link was made, and how many of its five have been shown.
  uint8_t target_set;
  uint8_t target_index;
  // Each side's hits so far: 0x100 for the current target, and 1 for any other
  // object that scores.
  uint16_t own_hit_tally;
  uint16_t peer_hit_tally;
  // Nonzero once one of our missiles has hit the opponent, until the opponent
  // is reported dead. The aircraft smokes meanwhile (a_fly.c).
  uint8_t peer_hit;
  // A decoy to tell the opponent about: 1 for a flare, 2 for chaff. It is sent
  // once, so it is lost if that packet is.
  uint8_t pending_decoy_command;
  // The opponent's death, as the packet just read reports it, for the answer to
  // confirm. 0 if there was none.
  uint8_t rx_event_opcode;
  // 4 less the number of records in the packet last received.
  uint8_t rx_packet_scan_residue;
  // When to send without having received anything: 100 ticks (1 second) after
  // the last packet sent.
  uint16_t packet_send_deadline;
  // Bit 7 is set while the opponent has stealth on.
  uint8_t peer_stealth_state;
} HeadToHeadState;

extern HeadToHeadState g_head_to_head;

// Runs the link for one frame: takes at most one packet from the serial driver,
// moves the opponent by it, and answers. If none comes for a second it sends
// one unasked. Does nothing outside head to head. g_game_tick has to be up to
// date.
void TickHeadToHeadPackets(void);

// Goes on to the next target of the set: makes it the mission's objective, and
// writes its name and map sector into the message that shows it. Do not call it
// once all five have been shown.
void ShowNextHeadToHeadTarget(void);

// Writes the two scores into the message that shows them. A player scores the
// hits on the targets, and the hits that the opponent wasted on other things.
void UpdateHeadToHeadScoreDigits(void);

#endif  // RETAL_S_LINK_H
