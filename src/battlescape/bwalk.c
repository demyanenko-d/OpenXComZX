// Ходьба юнита по фазам (банк 32; вынесена из вида bview.c — его банк 28 полон). Фазы и смещение
// спрайта — BattleUnit::keepWalking и Map::calculateWalkingOffset; перерисовка клеток шага — вид
// (bv_repaint), рисует идущего вид же по состоянию wk_* (bwalk.h).
#include <stdint.h>
#include "far.h"
#include "memmap.h"
#include "pages.h"
#include "bview.h"
#include "bwalk.h"
#include "bsprite.h"
#include "loader.h"
#include "mapgen.h"
#include "sfx.h"
#include <stddef.h>
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "units.h"
#include "bsmoke.h"

extern uint8_t pf_page;                  // scr_battle.c (Win1)

// Снимок окна карты в экран (bview.c bv_snapshot; вынесено из банка 28): строки окна VIEW_H из
// холста pg кольца 512x512 с позиции (gx, gy), по X — с заворотом
extern uint8_t vis_pg;                   // bview.c: видимый холст
extern uint8_t ar_on;                    // bview.c: стрелка над выбранным и её место (мировые)
extern int16_t ar_x, ar_y;

void bv_snap_copy(void) __banked
{
	uint16_t gx = (uint16_t)(rb_x - cam_x) & 511, gy = (uint16_t)(rb_y - cam_y) & 511;   // окно в кольце
	uint8_t pg = vis_pg;
	uint16_t w1 = 512 - gx;
	if (w1 > SCREEN_W) w1 = SCREEN_W;
	for (uint8_t r = 0; r < 144; r++) {
		uint16_t sy = (gy + r) & 511;
		far_t src = FAR(pg + (sy >> 5), (sy & 31) << 9), dst = FAR(SCREEN_PAGE + (r >> 5), (uint16_t)(r & 31) << 9);
		far_copy(dst, src + gx, w1);
		if (w1 < SCREEN_W) far_copy(dst + w1, src, SCREEN_W - w1);
	}
	// стрелка над выбранным — спрайт (bview.c arrow_show), в кольце её нет: в копию — по точкам
	// (TL_ARROW: 9 строк по 10 байт, 0 — прозрачно); split_stop спрячет спрайт
	int16_t ax = ar_x + cam_x, ay = ar_y + cam_y;
	if (!ar_on || ax < 0 || ax > SCREEN_W - 10 || ay < 0 || ay > 144 - 9) return;
	for (uint8_t r = 0; r < 9; r++) {
		uint8_t a[10], b[10];
		uint16_t y = (uint16_t)ay + r;
		far_t dst = FAR(SCREEN_PAGE + (y >> 5), ((y & 31) << 9) + (uint16_t)ax);
		far_read(FAR(pf_page + 1, TL_ARROW) + r * 10, a, 10);
		far_read(dst, b, 10);
		for (uint8_t k = 0; k < 10; k++) if (a[k]) b[k] = a[k];
		far_write(dst, b, 10);
	}
}

extern int16_t cam_x, cam_y;             // камера вида (bview.c, Win1)

// Клетки створок (тройки x, y, z до #FF; doors_anim): меняется только часть клетки — её спрайт 32x40,
// без полей под юнита. Здесь, а не в bview.c: в банке 28 места нет. Рядом стоящие (пара створок НЛО) — одной перерисовкой общего прямоугольника:
// у каждого куска сборка проходит все этажи, две клетки по 64x40 стоили ~3 кадра на шаг створки
void bv_cells(const uint8_t *cl) __banked
{
	int16_t lo = 0x7FFF, hi = -0x7FFF, top = 0x7FFF, bot = -0x7FFF;
	for (const uint8_t *p = cl; *p != 0xFF; p += 3) {
		int16_t wx = ((int16_t)p[0] - (int16_t)p[1]) * 16;
		int16_t wy = ((int16_t)p[0] + (int16_t)p[1]) * 8 - (int16_t)p[2] * 24;
		if (wx < lo) lo = wx;
		if (wx > hi) hi = wx;
		if (wy < top) top = wy;
		if (wy > bot) bot = wy;
	}
	if (hi - lo <= 64 && bot - top <= 32) { bv_repaint(lo, hi + 31, top, bot + 39); return; }
	for (; *cl != 0xFF; cl += 3) {
		int16_t wx = ((int16_t)cl[0] - (int16_t)cl[1]) * 16;
		int16_t wy = ((int16_t)cl[0] + (int16_t)cl[1]) * 8 - (int16_t)cl[2] * 24;
		bv_repaint(wx, wx + 31, wy, wy + 39);
	}
}

// Юнит в клетке на экране (Camera::isOnScreen для идущего, :558-597): точка у ног в окне карты
// с запасом в полклетки (у 2x2 — в клетку); панель во всю ширину — ниже окна не считается.
// Вынесено из bview.c: банку 28 нужно место под затенение (25 §4.2)
uint8_t bv_on_screen(uint8_t x, uint8_t y, uint8_t z, uint8_t big) __banked
{
	int16_t mx = big ? 32 : 16, my = big ? 16 : 20;
	int16_t sx = ((int16_t)x - y) * 16 + 16 + cam_x;
	int16_t sy = ((int16_t)x + y) * 8 - (int16_t)z * 24 + (big ? 24 : 32) + cam_y;
	return sx >= -mx && sx < SCREEN_W + mx && sy >= -my && sy < 144 + my;
}

extern volatile uint16_t frames;         // crt0.s

uint8_t wk_u = 0xFF;
uint8_t wk_ph, wk_mid, wk_end;
uint8_t wk_lx, wk_ly, wk_dx, wk_dy, wk_z;
int16_t wk_ox, wk_oy;
static uint8_t wk_d;                     // направление шага
static uint8_t wk_acc;                   // мс к следующей фазе
static uint16_t wk_fr;                   // кадр прошлого такта
// Шаг кончился, а стойку ещё не рисовали: следующий шаг пути начинается в том же такте
// (UnitWalkBState::think), и кадр стойки между клетками мелькал бы рывком рук и ног
static uint8_t wk_pend, wk_plx, wk_ply;  // прежняя клетка законченного шага — перерисовать с новым

#define TILE_W 32
#define TILE_H 40

// Смещение спрайта на фазе (Map::calculateWalkingOffset, юниты 1x1, без смены высоты пола):
// до середины — от прежней клетки к новой, после — от новой, где он уже числится
static const int8_t wo_x[8] = { 1, 1, 1, 0, -1, -1, -1, 0 };
static const int8_t wo_y[8] = { 1, 0, -1, -1, -1, 0, 1, 1 };

// Перерисовать прямоугольник обеих клеток шага (и строку-другую на качание торса); сверху — ещё
// стрелка над выбранным (y клетки − 7 со смещением шага: всегда между двумя клетками)
static uint8_t wk_last;                  // кто шёл последним: после шага его спрайт — стоя
static void walk_paint(uint8_t mid)
{
	us_one(wk_u != 0xFF ? wk_u : wk_last);   // спрайт по фазе (bsprite.c): ноги, руки, качание
	if (wk_u != 0xFF) {
		int8_t k = (int8_t)(wk_ph < wk_mid ? wk_ph : wk_ph - wk_end);
		wk_ox = k * 2 * wo_x[wk_d];
		wk_oy = -k * wo_y[wk_d];
	}
	int16_t lx = ((int16_t)wk_lx - wk_ly) * 16, dx = ((int16_t)wk_dx - wk_dy) * 16;
	int16_t ly = ((int16_t)wk_lx + wk_ly) * 8, dy = ((int16_t)wk_dx + wk_dy) * 8;
	int16_t b = -(int16_t)wk_z * 24;
	int16_t lo = lx < dx ? lx : dx, hi = (lx > dx ? lx : dx) + TILE_W - 1;
	int16_t top = (ly < dy ? ly : dy) + b - 8, bot = (ly > dy ? ly : dy) + b + TILE_H + 1;
	if (mid && bw_mid(lo, hi, top, bot)) return;   // середина шага бойца — вместе с обзором (стрелку
	bv_walk_repaint(lo, hi, top, bot);             //   переставит такт вида)
}

static void move_sound(uint8_t ph);

// Шаг бойца игрока: кадр середины пути — отложенным (blight.c bw_mid), вместе с перерисовками обзора
uint8_t bv_walk_tick_m(void) __banked
{
	bw_arm(1);
	uint8_t r = bv_walk_tick();
	bw_arm(0);
	return r;
}

void bv_walk(uint8_t i, uint8_t lx, uint8_t ly, uint8_t dx, uint8_t dy, uint8_t z, uint8_t d) __banked
{
	wk_u = i;
	wk_last = i;
	wk_z = z;
	wk_d = d & 7;
	wk_mid = 4 + 4 * (d & 1);
	wk_end = 8 + 8 * (d & 1);
	wk_ph = 0;
	wk_acc = 0;
	wk_fr = frames;
	if (wk_pend) {                       // хвост прошлого шага (прежняя клетка) — уже с фазой 0
		wk_pend = 0;
		wk_lx = wk_plx; wk_ly = wk_ply;
		wk_dx = lx; wk_dy = ly;
		walk_paint(0);
	}
	wk_lx = lx; wk_ly = ly;
	wk_dx = dx; wk_dy = dy;
	walk_paint(0);
	move_sound(0);
}

// Шаг кончился, нового нет (путь кончился, поворот, дверь): стойка в клетках шага
void bv_walk_done(void) __banked
{
	if (!wk_pend) return;
	wk_pend = 0;
	walk_paint(0);
}

// Фаза раз в 30 мс, кадр — 20 мс; отставшая перерисовка — фазы догоняют время (до трёх за такт).
// На середине юнит переходит в новую клетку, на последней — уже стоит в ней.
// UnitWalkBState::playMovementSound (:559-594): шаг по полу клетки, где юнит сейчас числится, — на фазах
// 3 и 7 звуки WALK_OFFSET + 2 · Footstep + 0/1 (Tile::getFootstepSound: пол, его перекрывает объект с
// Big_Wall <= 1), если юнит на экране. Вид со своим звуком (units moveSound: диски, танки, ...) — только
// он, в начале каждого шага (фаза 0); летающий над пустотой (BattleUnit::startWalking: нет пола —
// STATUS_FLYING) — FLYING_SOUND на фазе 1. Звук — в канал по месту на экране (sfx_at)
static void move_sound(uint8_t ph)
{
	uint8_t x = ph < wk_mid ? wk_lx : wk_dx, y = ph < wk_mid ? wk_ly : wk_dy, c[4];
	if (!bv_on_screen(x, y, wk_z, 0)) return;
	unit_t u;
	far_read(UNITS_FAR + (uint16_t)wk_u * sizeof u, &u, sizeof u);
	rtab_t t;
	uint8_t ms = 0xFF;
	if (u.type != 0xFFFF && rtab_open(RES_RULE_UNITS, &t) && u.type < t.n)
		ms = (uint8_t)rtab_word(&t, u.type, offsetof(r_units_t, move_sound));
	sfx_at(x, y);
	if (ms != 0xFF) {
		if (!ph) sfx_bat(ms);
		return;
	}
	uint16_t sx = mapgen_sx(), sy = mapgen_sy();
	far_t cell = mapgen_cells() + ((uint32_t)((uint16_t)wk_z * sy + y) * sx + x) * 4;
	far_read(cell, c, 4);
	uint8_t below = wk_z ? far_byte(cell - (uint32_t)sy * sx * 4 + 3) : 0;
	if (!c[0] && wk_z && !below) {       // пола нет — летит (Tile::hasNoFloor; объект внизу — опора)
		if (u.fly && ph == 1) sfx_batc(SC_FLYING);
		return;
	}
	if (ph != 3 && ph != 7) return;
	far_t pr = FAR(pf_page + 2, TV_PROPS + 4);
	int16_t fs = c[0] ? far_byte(pr + (uint16_t)c[0] * TV_PSIZE) : -1;
	if (c[3] && far_byte(FAR(pf_page + 1, TL_BIGW) + c[3]) <= 1) fs = far_byte(pr + (uint16_t)c[3] * TV_PSIZE);
	if (fs >= 0) sfx_batk(SC_WALK, (uint8_t)(fs * 2 + (ph == 7)));
}

uint8_t bv_walk_tick(void) __banked
{
	if (wk_u == 0xFF) return 0;
	uint8_t r = 0, n = 0;
	uint16_t f = frames;
	uint16_t a = wk_acc + (uint16_t)(f - wk_fr) * 20;
	wk_fr = f;
	// отставшая перерисовка: фазы догоняют время (до трёх за такт, промежуточные не рисуются) —
	// иначе шаг шёл по фазе на такт, а такт с перерисовкой — 3..5 кадров вместо 30 мс на фазу
	if (a > 90) a = 90;
	while (a >= 30) {
		a -= 30;
		wk_ph++; n++;
		uint8_t ph = wk_ph, mid = wk_mid;    // сравнения — с копиями (SDCC 4.5)
		if (ph == 1 || ph == 3 || ph == 7) move_sound(ph);
		if (ph == mid) { bv_walk_mid(wk_u, wk_dx, wk_dy); r = 1; break; }   // середина — заботы вызывающему
		if (ph >= wk_end) {                  // стойку не рисуем: дальше bv_walk или bv_walk_done
			fs_burnfloor(wk_u, wk_dx, wk_dy, wk_z, 1);   // силакоид — огонь в клетке (UnitWalkBState.cpp:181)
			wk_u = 0xFF;
			wk_pend = 1;
			wk_plx = wk_lx; wk_ply = wk_ly;
			wk_acc = 0;
			return 2;
		}
	}
	if (n) walk_paint(r == 1);
	wk_acc = (uint8_t)a;
	return r;
}

uint8_t bv_walking(void) __banked
{
	return wk_u;
}
