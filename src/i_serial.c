// i_serial.c: The serial port of the head-to-head game (i_serial.h), which
// the emulated PC does not have.
//
// gap 2545..25aa: the emulated PC has no serial port, so ProbeAndConfigureUart
//   finds none, as on a PC without one at that address, and the menus report
//   COMM PORT ERROR!. The flags and the queue of received bytes work, so that
//   f_comms.c needs no change.

#include "i_serial.h"

SerialLinkState g_serial_link = {kSerialNoPort};

// asm: ProbeAndConfigureUart 2545..2591
uint16_t ProbeAndConfigureUart(uint16_t port, uint8_t baud_hundreds,
                               uint8_t line_control, uint8_t interrupt_enable) {
  (void)port;
  (void)baud_hundreds;
  (void)line_control;
  (void)interrupt_enable;
  return kSerialNoPort;
}

void SerialInstallLinkIsr(uint16_t lines) {
  (void)lines;
}

void CloseCommsPort(uint16_t port) {
  (void)port;
}

void SerialLinkSetFlags(uint16_t bits) {
  g_serial_link.flags |= (uint8_t)bits;
}

void SerialLinkClearFlags(uint16_t bits) {
  g_serial_link.flags &= (uint8_t)~bits;
}

void SerialResetLink(void) {
  g_serial_link.flags = 0;
  g_serial_link.rx_write = g_serial_link.rx_read;
}

// asm: PlayHeadToHead c6c5..cc8c
void QueueSerialTxByte(uint8_t value) {
  (void)value;
}

void SendSerialBuffer(const uint8_t *bytes, uint16_t count) {
  (void)bytes;
  (void)count;
}

uint8_t ReadSerialRxByte(uint8_t *value) {
  if (g_serial_link.rx_read == g_serial_link.rx_write) {
    return 0;
  }
  *value = g_serial_link.rx_ring[g_serial_link.rx_read];
  ++g_serial_link.rx_read;
  return 1;
}
