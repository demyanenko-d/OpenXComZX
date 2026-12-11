// Экран инвентаря — вспомогательное (scr_inv2.c, банк 10). inv_boot и inv_has — в game.h.
#ifndef SCR_INV2_H
#define SCR_INV2_H

#include <stdint.h>

void inv_primer(int16_t x, int16_t y, uint8_t step) __banked;   // значок взведённой гранаты, шаг пульсации
uint8_t inv_grenade(uint16_t item) __banked;     // 1 — граната с таймером, 2 — бесконтактная, 0 — нет
void inv_unit_name(uint8_t unit, char *buf) __banked;   // имя юнита боя (солдат или тип пришельца)
void inv_cell(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t c, uint8_t in) __banked;   // клетка сетки
void inv_num(int16_t x, int16_t y, uint8_t v, uint8_t c) __banked;   // число стопки (NumberText)
void inv_warn_draw(uint16_t str) __banked;       // плашка WarningMessage
uint16_t inv_item_str(uint16_t item) __banked;   // имя предмета или «артефакт» (#FFFF — нет)
uint8_t inv_ammo_fits(uint16_t weapon, uint16_t ammo) __banked;
uint16_t inv_ammo_first(uint16_t weapon) __banked;   // первая обойма к оружию (#FFFF — не нужна)
uint16_t inv_clip(uint16_t item) __banked;       // патронов в обойме (999 — бесконечно)
void inv_cargo_add(uint8_t item) __banked;       // в груз корабля ctx.craft

void inv_close_bat(uint8_t page, uint8_t n, uint8_t unit) __banked;   // инвентарь в бою закрыт (unit #FF — перед боем)

#endif
