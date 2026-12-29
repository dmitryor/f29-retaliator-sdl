// i_serial.h: The serial port, for the head-to-head game. It opens and
// closes the port and moves bytes in and out. An interrupt does the moving,
// through two queues. What the bytes mean is up to f_comms.c.
//
// The emulated PC has no serial port, so none of this happens here:
// ProbeAndConfigureUart always returns kSerialNoPort, and nothing is ever
// sent or comes in. The descriptions say what the functions do on a PC that
// has one.
#ifndef RETAL_I_SERIAL_H
#define RETAL_I_SERIAL_H

#include <stdint.h>

// "No port": what ProbeAndConfigureUart returns if there is none, and
// port_base before one is opened.
enum {
  kSerialNoPort = 0xffff
};

// The flags of the connection. kLinkFlagTxBusy belongs to this file and is
// set while the port is sending. The others belong to f_comms.c.
// (Smc_HeadToHeadFlags, c45d.)
enum {
  kLinkFlagTxBusy = 0x01,
  kLinkFlagChatLine = 0x02,
  kLinkFlagHangUp = 0x04,
  kLinkFlagChangeString = 0x08,
  kLinkFlagPeerHungUp = 0x20,
  kLinkFlagPeerReady = 0x40,
  kLinkFlagPeerAnswered = 0x80
};

// The state of the port, with the queues of the bytes that have come in and
// of those still to go out. A queue is a ring of 256 bytes, and its indices
// are bytes, so that they wrap by themselves. It is empty when both indices
// are equal, so it can hold 255 bytes.
typedef struct SerialLinkState {
  uint16_t port_base;  // the port's I/O address, or kSerialNoPort
  uint8_t irq_bit;     // its interrupt line, as a bit; 0 if a port has
                       // never been opened
  uint8_t flags;       // the kLinkFlag bits
  uint8_t tx_index;    // the next byte to send
  uint8_t tx_limit;    // where the next byte to send is put
  uint8_t rx_write;    // where the next byte that comes in is put
  uint8_t rx_read;     // the next one to read
  uint8_t rx_ring[256];
  uint8_t tx_ring[256];
} SerialLinkState;

// The one port there is.
extern SerialLinkState g_serial_link;

// Tests whether there is a serial port at `port`, sets it up and turns its
// lines on. `baud_hundreds` is the speed / 100 and must not be 0.
// `line_control` has the form of a byte (3 is 8 bits, no parity, 1 stop bit)
// and `interrupt_enable` what the port interrupts for (7: a byte has come, a
// byte is out, an error). Returns `port`, or kSerialNoPort if none is there.
// Turns interrupts on.
uint16_t ProbeAndConfigureUart(uint16_t port, uint8_t baud_hundreds,
                               uint8_t line_control, uint8_t interrupt_enable);

// Installs the interrupt handler and lets the port's interrupt through.
// `lines` has a bit for each of the interrupt lines 0..7, and the lowest one
// set counts: 0x10 for the ports at 0x3xx, 0x08 for those at 0x2xx.
// CloseCommsPort undoes it.
void SerialInstallLinkIsr(uint16_t lines);

// Turns the port off, holds back its interrupt and puts the old handler
// back. Does nothing if bit 15 of `port` is set, as in kSerialNoPort. For
// 0x00ff, which f_comms.c stores when the player leaves the head-to-head
// page, it does all but turn the port off.
void CloseCommsPort(uint16_t port);

// Set and clear bits of the link flags, each as one update that the
// handler's own change to the byte cannot split.
void SerialLinkSetFlags(uint16_t bits);
void SerialLinkClearFlags(uint16_t bits);

// Clears all flags and throws away what has come in and not been read.
void SerialResetLink(void);

// Sends a byte, or queues it if the port is busy. If the queue is full the
// byte is lost.
void QueueSerialTxByte(uint8_t value);

// Sends `count` bytes in the same way. `count` must not be 0, which would
// send 65536.
void SendSerialBuffer(const uint8_t *bytes, uint16_t count);

// Takes the next byte that has come in. Returns 1, or 0 if there is none.
uint8_t ReadSerialRxByte(uint8_t *value);

#endif  // RETAL_I_SERIAL_H
