// Вид наземного боя (bview.c, банк 28): холсты карты, дисплей-лист, камера, курсор клетки,
// стрелка над выбранным, фазы ходьбы. Логика боя (scr_battle.c, банк 31) говорит виду, что
// изменилось, а юнитов передаёт записями runit_t через рабочую страницу (loader.h TL_RUNITS).
#ifndef BVIEW_H
#define BVIEW_H

#include <stdint.h>
#include "far.h"

// Юнит для отрисовки (8 байт): клетка, направление, флаги, лист кадров
#define RU_ALIVE   1           // рисовать (жив и виден)
#define RU_KNEEL   2           // на колене
#define RU_BIG     4           // 2x2 клетки: x, y — северный угол, каждая клетка рисует свою четверть
#define RU_AIM     8           // целится (STATUS_AIMING, BattleUnit::aim): рука rarmShoot, кадр
                               //   двуручного — (dir + 2) % 8 (UnitSprite.cpp:379-384, 413-416)
typedef struct {
	uint8_t x, y, z, dir, flags;
	uint8_t sheet;             // 0 — лист бойца X-COM по частям, иначе лист брони s (loader.h TL_SHI,
	uint8_t pad[2];            //   TL_ASH: собранные кадры листа s — с записи (s - 1) * ASH_N)
} runit_t;                     // спрайт по частям из этой записи собирает bsprite.c (TV_UPD)

// Что нужно виду о миссии (заполняет логика после bat_load)
typedef struct {
	far_t cells;
	uint8_t sx, sy, sz;
	uint8_t page;              // рабочая страница боя (таблицы — во второй, loader.h)
	uint8_t fog;               // туман войны (vision.h vis_fog_page): PG_NONE — видно всё
} bvload_t;

void bv_open(void) __banked;                 // холсты, сплит, курсор боя
void bv_close(void) __banked;                // отдать список вида, вернуть экран
uint8_t bv_load(const bvload_t *q) __banked; // таблицы вида из рабочей страницы, камера в центр
void bv_sync(uint8_t n) __banked;            // юниты: n записей runit_t из TL_RUNITS; предметы на полу (TV_FLOOR)
void bv_tile(uint8_t part) __banked;         // запись части из TL_TILES (створки НЛО)
void bv_cell(uint8_t x, uint8_t y, uint8_t z) __banked;   // перерисовать клетку
void bv_cells(const uint8_t *cl) __banked;                // клетки створок (тройки до #FF) — их части (bwalk.c)
void bv_draw(void) __banked;                 // EVT_DRAW: дорисовать или собрать вид заново
void bv_cur_off(void) __banked;              // курсор клетки снять на время выстрела (CT_NONE)
void bv_redraw(void) __banked;               // собрать вид заново при следующей отрисовке
void bv_suspend(void) __banked;              // поверх боя открывается окно (инвентарь)
// «Hidden Movement»: 1 — экран показывает основной холст (там рисуют сообщение) вместо карты,
// 0 — снова карта (она в своих холстах цела, без пересборки)
void bv_message(uint8_t on) __banked;
// Поверх боя — окно, которое холсты карты не трогает (окно хода): по возвращении вид не
// собирается заново, только снова ставится сплит
void bv_pause(void) __banked;
void bv_snapshot(void) __banked;             // то же, но карта остаётся картинкой под окном
void bv_snap_copy(void) __banked;   // её копия (bwalk.c, банк 32): окно камеры видимого холста
void bv_tick(uint8_t sel) __banked;          // прокрутка, курсор клетки, стрелка над sel
void bv_center(uint8_t x, uint8_t y) __banked;   // камера на клетку (этаж — камеры)
uint8_t bv_on_screen(uint8_t x, uint8_t y, uint8_t z, uint8_t big) __banked;   // юнит в клетке виден на экране
uint8_t bv_level(void) __banked;
void bv_set_level(uint8_t l, uint8_t recenter) __banked;
void bv_all_levels(void) __banked;           // «1/2»: все этажи или только текущий
uint8_t bv_cursor(uint8_t *x, uint8_t *y) __banked;   // клетка под мышью; 1 — на поле
void bv_aim(uint8_t aim) __banked;           // курсор клетки — прицел (CT_AIM) или рамка
// Шаг идущего юнита i из (lx, ly) в (dx, dy) по направлению d: фазы ходьбы рисует вид
void bv_walk(uint8_t i, uint8_t lx, uint8_t ly, uint8_t dx, uint8_t dy, uint8_t z, uint8_t d) __banked;
// Такт ходьбы: 0 — идёт (или никто), 1 — прошёл середину (числится в новой клетке), 2 — дошёл
uint8_t bv_walk_tick(void) __banked;
// Шаг бойца игрока (bwalk.c): как bv_walk_tick, но на середине пути кадр шага откладывается — с ним
// вместе (bw_repaint) ложатся перерисовки обзора (туман, свет); bw_flush — нарисовать отложенное.
// Отложенное — blight.c (банк 41, его память): в Win1 и банке 32 места нет
uint8_t bv_walk_tick_m(void) __banked;
void bw_arm(uint8_t on) __banked;
uint8_t bw_mid(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked;   // 1 — отложено
void bw_repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked;
void bw_flush(void) __banked;
void bv_walk_done(void) __banked;            // после 2: новый шаг не начат — нарисовать стойку
uint8_t bv_walking(void) __banked;           // кто идёт (#FF — никто)
// Для ходьбы (bwalk.c): перерисовать прямоугольник вида (мировые); идущий i — в клетке (x, y)
void bv_repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked;
// То же для фазы шага: стрелку выбранного идущего ставит на новое место до перерисовки
void bv_walk_repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked;
// Нарисованная область вида (мировые; в Win1 — читать можно из любого банка), dl_ok — она есть.
// Функции под это в банке 28 места нет
extern int16_t vx_lo, vx_hi, vy_lo, vy_hi;
extern uint8_t dl_ok;
// Камера (начало координат карты на экране; Win1): сдвиг без пересборки — записать и звать bv_draw
// (дорисует въехавшие полосы; сдвиг не больше окна). Скачок за снарядом и возврат камеры — bfx.c
extern int16_t cam_x, cam_y;
extern int16_t rb_x, rb_y;                    // начало кольца холстов карты (bview.c draw_map)
void bv_walk_mid(uint8_t i, uint8_t x, uint8_t y) __banked;
// Спрайты поверх вида (пуля, вспышка — bfx.c): n записей в третьей рабочей странице (loader.h
// TV_FX); перерисовать прямоугольник [lo, hi] x [top, bot] (мировые) — прежние и новые
void bv_fx(uint8_t n, int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked;

#endif
