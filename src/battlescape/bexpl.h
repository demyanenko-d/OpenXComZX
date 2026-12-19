// Взрывы (bexpl.c, банк 39): гранаты в конце хода, площадной взрыв на экране и урон по площади.
#ifndef BEXPL_H
#define BEXPL_H

#include <stdint.h>
#include "far.h"

// Карта боя и юниты (на стеке вызывающего)
typedef struct {
	uint8_t page;              // рабочая страница боя
	far_t cells;
	uint8_t sx, sy, sz;
	uint8_t n;                 // юнитов (units.h UNITS_FAR)
} exreq_t;

// BattlescapeGame::endTurn: гранаты на земле с таймером 0 взрываются (по одной, камера на
// взрыв), таймеры остальных гранат — на ход меньше. 1 — что-то взорвалось (обзор и конец боя —
// заново). Код — bproj.c (банк 42)
uint8_t ex_turn(const exreq_t *q) __banked;
// Сбитый НЛО: источники питания взрываются (explodePowerSources), без экрана — при сборке карты
void ex_crash(const exreq_t *q) __banked;
// Площадной взрыв предмета item (ExplosionBState с предметом) в точке v[0..2] (воксели) и цепь взрывов
// местности за ним; by — стрелок (#FF — нет). Зовёт bproj.c: снаряд со взрывчаткой, бесконтактная граната
void ex_item(const exreq_t *q, const int16_t *v, uint16_t item, uint8_t by) __banked;
// Выбывший юнит u со способностью «взрыв при гибели» (specab 1, 3) взрывается; by — его убийца
void ex_unit(const exreq_t *q, uint8_t u, uint8_t by) __banked;
// Пуля в часть местности (пол, стену, объект) в точке v (воксели) мощностью power — Tile::damage
void ex_hit_tile(const exreq_t *q, int16_t vx, int16_t vy, int16_t vz, uint8_t part, uint16_t power) __banked;

// Цели миссии (SavedBattleGame: objectiveType, objectivesNeeded/Destroyed; bexpl.c — их сносит
// detonate). После сборки карты: dep — развёртывание, fresh — новый бой (не следующая фаза)
#define SPECIAL_MUST_DESTROY 14    // SpecialTileType MUST_DESTROY (Mod/MapData.h)
void ex_obj_setup(uint8_t page, uint16_t dep, uint8_t fresh) __banked;
#define OB_ALL  1                  // allObjectivesDestroyed
#define OB_MUST 2                  // getObjectiveType() == MUST_DESTROY
uint8_t ex_obj(void) __banked;
// Снесены все цели не MUST_DESTROY — окно objectivePopup ждёт показа (1 — раз, флаг сброшен)
uint8_t ex_obj_pop(void) __banked;

#endif
