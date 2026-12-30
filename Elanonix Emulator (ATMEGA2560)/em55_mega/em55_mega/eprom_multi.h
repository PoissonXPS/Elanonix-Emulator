// 1 / 2 / 4 EPROM support: the chip number comes from the address bits above the chip size, /CE1../CE4 pick the chip.
// Portable (AVR sketch + PC test).  Chip k holds bytes k*SIZE .. (k+1)*SIZE-1 (that is what SONiX SPLIT writes: .BN1, .BN2 ... back to back).
#pragma once
#include <stdint.h>
static uint8_t ce_n = 1;               // number of EPROMs: 1, 2 or 4
static uint8_t ce_tab[64];             // upper address byte (A16..A23) -> chip number 0..3
static void ce_setup(uint8_t n, uint8_t size_shift) {     // size_shift: 16 = 27C512, 19 = 27C4001, 20 = 27C801
  ce_n = n;
  for (uint8_t hi = 0; hi < 64; hi++) ce_tab[hi] = (uint8_t)((((uint32_t)hi << 16) >> size_shift) & (n - 1));   // beyond the last chip the numbers wrap (like unconnected upper address lines)
}
static inline uint8_t ce_chip(uint32_t a) { return ce_tab[(uint8_t)(a >> 16) & 63]; }
