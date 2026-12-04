// Снаряды и мины боя (bproj.c, банк 16): снаряд со взрывчаткой, бесконтактная граната.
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

#endif
