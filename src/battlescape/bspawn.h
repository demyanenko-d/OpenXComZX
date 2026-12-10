// Превращение юнитов — зомби (bspawn.c, банк 17): заражение ударом, convertInfected, convertUnit
#ifndef BSPAWN_H
#define BSPAWN_H

#include <stdint.h>

void sp_reset(void) __banked;                        // вход в бой: заражённых нет
// Удар оружием weapon по юниту v попал: zombieUnit оружия — заразить (боец X-COM или мирный житель)
void sp_infect(uint8_t v, uint16_t weapon) __banked;
// Юнит i (уже выбыл или заражён на ногах) превращается, если есть в кого: новый пришелец — записью
// nunits, nunits растёт; вернёт новое число юнитов (0 — превращения нет: трупу — на пол)
uint8_t sp_convert(uint8_t page, uint8_t i) __banked;
// После удара (convertInfected): заражённый i на ногах — превратить; вернёт как sp_convert
uint8_t sp_after(uint8_t page, uint8_t i) __banked;

#endif
