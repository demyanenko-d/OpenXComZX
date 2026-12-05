// Спрайт юнита по частям (bsprite.c, банк 20): порт UnitSprite::drawRoutine0/1/4/6 с предметами в
// руках, sortRifles и позой прицеливания (REF/OpenXcom/src/Battlescape/UnitSprite.cpp). Из записи
// вида (runit_t), рук (loader.h TL_UHS) и листа юнита (TL_SHI) собирается список частей TV_UPD —
// вид (bview.c) только выкладывает их в дисплей-лист.
#ifndef BSPRITE_H
#define BSPRITE_H

#include <stdint.h>

void us_reset(uint8_t page) __banked;        // новый бой или новые кадры рук: собрать всех заново
void us_sync(uint8_t page, uint8_t n) __banked;   // n юнитов: собрать изменившихся (bv_sync)
void us_one(uint8_t i) __banked;             // юнит i (фаза ходьбы — bwalk.c)
// Лист брони s (1..ASH_MAX) пришельца: собранный ASHEET res или лист частей (armors.parts) — в
// страницы пула (*pg, *np), записи TL_ASH (у листа частей — только кадры падения) и TL_SHI[s].
// armor — правило armors, size — клеток по стороне. 1 — загружен
uint8_t us_sheet(uint8_t page, uint8_t s, uint16_t res, uint16_t armor, uint8_t size, uint8_t *pg, uint8_t *np) __banked;
// BattleUnit::aim: юнит i целится (on) или опустил оружие — запись виду с RU_AIM и его направлением,
// перерисовка его клеток (n — юнитов всего)
void us_aim(uint8_t page, uint8_t i, uint8_t n, uint8_t on) __banked;

#endif
