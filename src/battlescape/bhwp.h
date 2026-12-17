// Техника X-COM в бою (bhwp.c, банк 14; BattlescapeGenerator::addXCOMVehicle)
#ifndef BHWP_H
#define BHWP_H

#include <stdint.h>
#include "units.h"

// Машины груза корабля отряда — юнитами в TL_UNITS после n солдат; вернёт новое число юнитов отряда
uint8_t hwp_deploy(const bload_t *q, uint8_t n) __banked;
// Встроенное оружие и боезапас машине i (после bi_crew)
void hwp_items(uint8_t page, uint8_t i) __banked;
// Разбор: погибшая машина — с груза корабля craft, у уцелевшей — остаток боезапаса
void hwp_after(uint8_t page, uint8_t nsold, uint8_t craft) __banked;

#endif
