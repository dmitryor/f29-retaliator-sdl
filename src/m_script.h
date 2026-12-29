// m_script.h: The byte format of text scripts, spelled as C string pieces,
// and the one routine that walks it without drawing.
//
// The game stores its screen text as scripts: byte streams that mix glyphs
// with drawing commands. A script is data, so any module may hold one. This
// header only says how one is written; the interpreter that draws scripts is
// v_text.h.
//
// A script is divided into chunks. A chunk ends at the first byte with bit 7
// set, and that byte still counts: its low seven bits are the chunk's last
// byte. Ignoring bit 7, each byte is one of:
//
//   0x02..0x09  a command, followed by its operand bytes
//   0x0a..0x1f  move the pen right by (byte - 9) pixels
//   0x20..0x67  draw a glyph
//   0x68..0x7e  run a stock phrase, itself a chunk, then continue
//
// A script literal concatenates ordinary characters, which are glyphs, with
// the pieces below. An operand is a string piece too, for example
// TEXT_VM_COLOR("\x0d"). To end a chunk, set bit 7 on its last byte, as in
// "OK\xa1" for "OK!", or use a TEXT_VM_END_ command.
#ifndef RETAL_M_SCRIPT_H
#define RETAL_M_SCRIPT_H

#include <stdint.h>

// Commands.

// Runs a chunk that the caller of the interpreter supplied, then continues.
#define TEXT_VM_CALL_BX "\x02"
// Sets the row step that TEXT_VM_NEWLINE applies.
#define TEXT_VM_LINE_HEIGHT(height) "\x03" height
// Moves the pen down one line and back to the left margin.
#define TEXT_VM_NEWLINE "\x04"
// Ends the current chunk at once.
#define TEXT_VM_ABORT "\x05"
// Sets the two colours of the proportional font, one per glyph layer.
#define TEXT_VM_COLORS(layer_a, layer_b) "\x06" layer_a layer_b
// Sets the colour the fixed-width fonts draw in.
#define TEXT_VM_COLOR(color) "\x07" color
// Moves the pen to a screen position, given as the row and then half the
// column, and makes that column the left margin.
#define TEXT_VM_AT(row, half_column) "\x08" row half_column
// Moves the pen to a column on the current row, given as half the column.
#define TEXT_VM_COLUMN(half_column) "\x09" half_column

// The same commands with bit 7 set, for the end of a chunk. The command still
// runs, with its operands.
#define TEXT_VM_END_CALL_BX "\x82"
#define TEXT_VM_END_LINE_HEIGHT(height) "\x83" height
#define TEXT_VM_END_NEWLINE "\x84"
#define TEXT_VM_END_COLORS(layer_a, layer_b) "\x86" layer_a layer_b
#define TEXT_VM_END_AT(row, half_column) "\x88" row half_column

// Stock phrases, each named for its text. The last two are not fixed text:
// TEXT_VM_COMMS_STATUS is the status line of the head-to-head page, and
// TEXT_VM_H2H_CHAT the last line of chat from the opponent.
#define TEXT_VM_SCENARIO "\x68"
#define TEXT_VM_COLON_SELECT "\x69"
#define TEXT_VM_MISSION "\x6a"
#define TEXT_VM_FIRE_AND_FORGET "\x6b"
#define TEXT_VM_MISSILE "\x6c"
#define TEXT_VM_TEST_RANGE "\x6d"
#define TEXT_VM_UNSELECTABLE "\x6e"
#define TEXT_VM_THE "\x6f"
#define TEXT_VM_FORCES "\x70"
#define TEXT_VM_ENEMY "\x71"
#define TEXT_VM_HAVE "\x72"
#define TEXT_VM_RED_ARMY "\x73"
#define TEXT_VM_BER_2002 "\x74"
#define TEXT_VM_THURSDAY "\x75"
#define TEXT_VM_TH_JULY_2002 "\x76"
#define TEXT_VM_HIT_ESC_TO "\x77"
#define TEXT_VM_COMPLETED "\x78"
#define TEXT_VM_YOU_WERE "\x79"
#define TEXT_VM_PRESS_FIRE "\x7a"
#define TEXT_VM_DISK_TO_STORE "\x7b"
#define TEXT_VM_GROUND "\x7c"
#define TEXT_VM_COMMS_STATUS "\x7d"
#define TEXT_VM_H2H_CHAT "\x7e"

// Returns the start of the chunk that lies `count` chunks after `pool`,
// where `pool` points at the start of a chunk: a count of 0 returns `pool`
// itself. A chunk pool is a run of chunks stored back to back and indexed
// this way.
const uint8_t *TextVmSkipChunks(const uint8_t *pool, uint8_t count);

#endif  // RETAL_M_SCRIPT_H
