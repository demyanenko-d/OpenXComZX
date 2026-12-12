// Путевые точки ракеты пришельца (bwaypt.c, банк 14; AIModule::wayPointAction)
#ifndef BWAYPT_H
#define BWAYPT_H

#include <stdint.h>
#include "rules.h"
#include "units.h"
#include "vision.h"
#include "bitems.h"
#include "bact.h"
#include "bai.h"

// Выстрел a (стрелок, карта), цель — юнит tgt, путь к ней — np направлений path (поиск пути). Точки — по 3 байта
// (x, y, z) в out, не больше max. Вернёт число точек; 0 — последняя не в цели (пуска нет)
uint8_t wp_plan(const bashot_t *a, uint8_t tgt, const uint8_t *path, uint8_t np, uint8_t max, uint8_t *out) __banked;
// Ход пришельца a ракетницей b (правило w, цена пуска cost, рука right): цель и точки (wayPointAction). Вернёт 0 —
// пуска нет (нет точек у оружия, мало времени, нет годной цели, путь ракеты не дошёл); aim = 0 — 1 + направление к
// первой точке (повернуться); aim = 1 — пустил, 9
typedef struct {
	const aictx_t *c;
	const unit_t *u;
	const vu_t *v;
	const bitem_t *b;
	const r_items_t *w;
	uint8_t a, intel, right, cost, aim;
} wpgo_t;
uint8_t wp_go(const wpgo_t *g) __banked;
// Граната пришельца g->a в цель tg (grenadeAction; нужны c, u, v, a, intel): 1 — бросил (u в памяти устарел)
uint8_t wp_gren(const wpgo_t *g, uint8_t tg) __banked;

#endif
