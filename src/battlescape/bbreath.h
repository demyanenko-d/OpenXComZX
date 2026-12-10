// Пузыри дыхания под водой (bbreath.c, банк 39) — аппаратные спрайты TSU над юнитами
#ifndef BBREATH_H
#define BBREATH_H

#include <stdint.h>

void br_reset(void) __banked;    // вход в бой (blight.c lt_build): никто не дышит, плитки — заново
void br_tick(void) __banked;     // такт боя: раз в 100 мс — выдохи и их спрайты
void br_show(void) __banked;     // спрайты на место (камера сдвинулась; вид снят — спрятать)

#endif
