// Снаряды и мины боя (bproj.c, банк 42): снаряд со взрывчаткой, бесконтактная граната.
#ifndef BPROJ_H
#define BPROJ_H

#include <stdint.h>
#include "bfire.h"
#include "bact.h"
#include "bexpl.h"

// Пуля долетела (bact.c ba_shot, после траектории s и полёта на экране): у снаряда со взрывчаткой
// (радиус взрыва не 0) — площадной взрыв в точке удара. 1 — снаряд такой (точечного попадания нет),
// 0 — обычная пуля
uint8_t bp_shot(const bashot_t *a, const shot_t *s) __banked;
// Юнит u закончил шаг (UnitWalkBState.cpp:204): взведённая бесконтактная граната в его клетке или
// соседней на том же этаже взрывается (одна). 1 — взорвалась: путь обрывается, обзор и конец боя — заново
uint8_t bp_prox(const exreq_t *q, uint8_t u) __banked;

// Пуск ракеты (BA_LAUNCH, путевые точки). Выбрано действие — bp_start (рука right юнита unit: сколько
// точек можно); щелчок по карте в прицеле — bp_click (right — правая кнопка): 0 — обработан, 1 — выйти из
// прицела, 2 — пуск по точкам, первая — в *tx, *ty (выстрел — ba_fire, полёт — bp_launch). bp_tick —
// каждый такт (кнопка пуска идёт за камерой), bp_clear — убрать точки, метки и кнопку
extern uint8_t bp_wpn;                   // поставлено точек (Win1; загрузка боя обнуляет — bfx.c)
void bp_start(uint8_t page, uint8_t unit, uint8_t right) __banked;
uint8_t bp_click(uint8_t right, uint8_t *tx, uint8_t *ty) __banked;
void bp_tick(void) __banked;
void bp_clear(void) __banked;
// Полёт по точкам (ba_fire, банк 37; время и обойма уже потрачены) и взрыв в конце
void bp_launch(const bashot_t *a) __banked;

// Панель боя по юниту i (bpanel.c, банк 42; бывший draw_panel экрана боя): nsold — бойцов (0 — пусто)
void bp_panel(uint8_t nsold, uint8_t i, uint8_t reserve, uint8_t res_kneel, uint8_t page) __banked;

#endif
