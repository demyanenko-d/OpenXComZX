#ifndef BSCR_H
#define BSCR_H
#include <stdint.h>
#include "scrdef.h"
// Описание окна боя id (bscr.c, банк 13): 1 — есть
uint8_t bat_tab(uint8_t id, sdef_t *s, wdef_t *w) __banked;
#endif
