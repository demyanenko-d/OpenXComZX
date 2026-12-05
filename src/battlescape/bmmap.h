// Мини-карта боя (bmmap.c, банк 21): MiniMapState и MiniMapView (SCR_MINIMAP).
#ifndef BMMAP_H
#define BMMAP_H

#include <stdint.h>
#include "ui.h"

uint8_t mm_get(sdef_t *s, wdef_t *w) __banked;
uint8_t mm_event(uint8_t ev, uint8_t arg) __banked;

#endif
