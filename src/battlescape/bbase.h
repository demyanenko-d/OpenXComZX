// Бой обороны базы X-COM (bbase.c, банк 14).
#ifndef BBASE_H
#define BBASE_H

#include <stdint.h>

// Отряд миссии (mis_crew): #8000 | база — оборона базы, иначе корабль
#define CREW_BASE(c)   (((c) & 0xFF00) == 0x8000)

// Вещи для боя со склада базы b и из груза её кораблей (не в полёте): номера items и количества
// (до 255) в ci/cq, не больше max строк; вернёт число строк
uint8_t bb_stock(uint8_t b, uint8_t *ci, uint8_t *cq, uint8_t max) __banked;

// Строка брифинга slot обороны базы b (bstage.c st_brief_text)
void bb_brief(uint8_t slot, char *buf, uint8_t b) __banked;

// Отладочное оружие (bitems.c bi_crew): первое ручное огнестрельное без исследований и его обойма
uint8_t bb_debug_gun(uint16_t *gun, uint16_t *clip, uint8_t *rounds) __banked;

#endif
