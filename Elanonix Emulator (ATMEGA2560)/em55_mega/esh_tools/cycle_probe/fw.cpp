// cycle-cost probe: same esha_next + eprom_read_raw access pattern as the sketch (build -Os, ATmega2560)
#include <avr/io.h>
#include <avr/interrupt.h>
#include <stdint.h>
#include <stdbool.h>
#include "/mnt/user-data/outputs/em55_mega/em55_mega/eshaudio.h"
static const uint8_t k_mask = 0x07;
static inline uint8_t eprom_read_raw(uint32_t a) {
  PORTK = (PORTK & 0xF0) | ((a >> 16) & k_mask); PORTL = (uint8_t)(a >> 8);
  PORTC = (uint8_t)a;
  __asm__ __volatile__("nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n");
  return PINA;
}
static ESHAudio ea; static volatile uint8_t ea_gain = 8; static volatile bool ea_mute=false;
volatile uint8_t reads;  // unused
static uint8_t ea_out=128;
ISR(TIMER3_COMPA_vect) {
  PORTE |= 1;
  OCR1A = ea_out;
  uint8_t v = esha_next(&ea, eprom_read_raw);
  int16_t o = 128 + ((((int16_t)v - 128) * (int16_t)ea_gain) >> 3);
  ea_out = ea_mute ? 128 : (uint8_t)o;
  PORTE &= ~1;
}
int main() {
  DDRE = 1; DDRC = 0xFF; DDRL = 0xFF; DDRK = 0x0F; DDRA = 0;
  TCCR1A = 0x81; TCCR1B = 0x09;
  esha_start(&ea, 0xA40, false);
  TCCR3A = 0; TCCR3B = _BV(WGM32) | _BV(CS30); OCR3A = 1151; TIMSK3 = _BV(OCIE3A);
  sei();
  for (;;) {}
}
