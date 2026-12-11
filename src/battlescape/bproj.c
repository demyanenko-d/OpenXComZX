// Снаряды и мины боя (банк 42: в банках боя места нет): снаряд со взрывчаткой (ProjectileFlyBState::think
// REF/OpenXcom/src/Battlescape/ProjectileFlyBState.cpp:564-577 -> ExplosionBState с обоймой) и бесконтактная
// граната (BattlescapeGame::checkForProximityGrenades, BattlescapeGame.cpp:2134-2169), ракета по путевым
// точкам (BA_LAUNCH, ниже). Сам площадной взрыв — bexpl.c (банк 39, ex_item).
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "memmap.h"
#include "input.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "loader.h"
#include "pathfind.h"
#include "units.h"
#include "bitems.h"
#include "bview.h"
#include "bfx.h"
#include "bfire.h"
#include "bact.h"
#include "bexpl.h"
#include "bproj.h"
#include "bmedi.h"

// RuleItem::getExplosionRadius (RuleItem.cpp:541-571): радиус площадного взрыва; у оружия ближнего боя
// взрыва нет (ExplosionBState::init :78-80), при мощности 0 — тоже (:139-142)
static uint8_t area(const r_items_t *w)
{
	int16_t rad = w->blast_radius;
	uint8_t dt = w->damage_type;
	if (rad < 0) rad = dt == 2 ? w->power / 30 + 1 : (dt == 3 || dt == 6 || dt == 9) ? w->power / 20 : 0;
	return w->battle_type == BT_MELEE || !w->power ? 0 : rad != 0;
}

// Снаряд — обойма, у оружия без обоймы — оно само (BattleItem::getAmmoItem). Площадной взрыв там, где
// снаряд остановился: в юните — сама точка удара, иначе на два шага раньше (getPosition(-2),
// :566-571); улетел за карту — ничего (:564)
uint8_t bp_shot(const bashot_t *a, const shot_t *s) __banked
{
	rtab_t t;
	r_items_t w;
	exreq_t q;
	uint16_t it = a->ammo != 0xFFFF ? a->ammo : a->weapon;
	if (!rtab_open(RES_RULE_ITEMS, &t) || it >= t.n) return 0;
	rtab_get(&t, it, &w);
	if (!area(&w)) return 0;
	int8_t r = s->res;
	if (r == V_EMPTY || r == V_OUTOFBOUNDS) return 1;
	q.page = a->page; q.cells = a->cells; q.sx = a->sx; q.sy = a->sy; q.sz = a->sz; q.n = a->n;
	ex_item(&q, r == V_UNIT ? &s->vx : &s->px, it, a->shooter);
	return 1;
}

// Граната b (запись a) взрывается: со склада (removeItem) — и ExplosionBState в середине клетки на высоте
// z · 24 ∓ T_Level (up — знак «+», как у бесконтактной); автора взрыва (getPreviousOwner) у нас нет
static void det(const exreq_t *q, far_t a, const bitem_t *b, uint8_t up)
{
	far_fill(a, BI_NONE, 1);
	fl_rebuild(q->page);
	bv_sync(q->n);
	bv_cell(b->x, b->y, b->z);
	uint8_t c[4];
	far_read(q->cells + ((uint32_t)((uint16_t)b->z * q->sy + b->y) * q->sx + b->x) * 4, c, 4);
	int8_t tl = c[0] ? (int8_t)far_byte(FAR(q->page, PF_TLEVEL) + c[0]) : 0;
	if (c[3]) { int8_t o = (int8_t)far_byte(FAR(q->page, PF_TLEVEL) + c[3]); if (o < tl) tl = o; }
	int16_t p[3];
	p[0] = (int16_t)b->x * 16 + 8; p[1] = (int16_t)b->y * 16 + 8;
	p[2] = (int16_t)b->z * 24 + (up ? tl : -tl);
	ex_item(q, p, b->item, 0xFF);
}

// Бесконтактная граната взведена — таймер 0 (rounds 1, bitems.h; ActionMenuState взводит её сразу на 0).
// Записи предметов перебираются раз за проверку (кандидаты рядом с юнитом), порядок клеток — по кандидатам
#define CAND_MAX 8
uint8_t bp_prox(const exreq_t *q, uint8_t u) __banked
{
	rtab_t t;
	unit_t v;
	bitem_t b;
	uint8_t cand[CAND_MAX], nc = 0;
	far_read(UNITS_FAR + (uint16_t)u * sizeof v, &v, sizeof v);
	if (!v.alive || !rtab_open(RES_RULE_ITEMS, &t)) return 0;
	uint8_t s = v.size, z = v.z;
	far_t tb = FAR(q->page + 1, TL_BITEMS);
	bitem_t blk[16];                         // записи — пачками: проверка идёт на каждом шаге каждого юнита
	for (uint16_t i0 = 0; i0 < BI_MAX && nc < CAND_MAX; i0 += 16) {
		far_read(tb + i0 * sizeof b, blk, sizeof blk);
		for (uint8_t j = 0; j < 16 && nc < CAND_MAX; j++) {
			const bitem_t *e = &blk[j];
			uint8_t bz = e->z;               // сравнения — с копиями (SDCC 4.5)
			if (e->owner != BI_GROUND || e->rounds != 1 || bz != z) continue;
			// клетка юнита или соседняя: x в [v.x - 1, v.x + s]
			if ((uint8_t)(e->x - v.x + 1) > s + 1 || (uint8_t)(e->y - v.y + 1) > s + 1 || e->item >= t.n) continue;
			if ((uint8_t)rtab_word(&t, e->item, offsetof(r_items_t, battle_type)) != BT_PROXIMITYGRENADE) continue;
			cand[nc++] = (uint8_t)(i0 + j);
		}
	}
	// порядок оригинала: клетка юнита x = s-1..0, y = s-1..0, сосед tx = -1..1, ty = -1..1 — первая найденная
	for (int8_t x = (int8_t)(s - 1); x >= 0; x--)
		for (int8_t y = (int8_t)(s - 1); y >= 0; y--)
			for (int8_t tx = -1; tx < 2; tx++)
				for (int8_t ty = -1; ty < 2; ty++)
					for (uint8_t k = 0; k < nc; k++) {
						far_t a = tb + (uint16_t)cand[k] * sizeof b;
						far_read(a, &b, sizeof b);
						if (b.x != (uint8_t)(v.x + x + tx) || b.y != (uint8_t)(v.y + y + ty)) continue;
						bv_walk_done();              // идущий — стойкой (шаг кончился)
						det(q, a, &b, 1);            // z · 24 + T_Level (:2155)
						return 1;
					}
	return 0;
}

// BattlescapeGame::endTurn (BattlescapeGame.cpp:374-416): гранаты на земле с таймером 0 взрываются по
// одной (камера на взрыв), точка — z · 24 − T_Level (:385); таймеры остальных гранат — на ход меньше
// (:410-416). Вынесено из bexpl.c (банк 39 полон)
uint8_t ex_turn(const exreq_t *q) __banked
{
	rtab_t t;
	bitem_t b;
	uint8_t any = 0;
	far_t tb = FAR(q->page + 1, TL_BITEMS);
	if (!rtab_open(RES_RULE_ITEMS, &t)) return 0;
	for (uint16_t i = 0; i < BI_MAX; i++) {  // горячие гранаты на земле
		far_t a = tb + i * sizeof b;
		far_read(a, &b, sizeof b);
		if (b.owner != BI_GROUND || b.rounds != 1 || b.item >= t.n) continue;
		if ((uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, battle_type)) != BT_GRENADE) continue;
		det(q, a, &b, 0);
		any = 1;
	}
	for (uint16_t i = 0; i < BI_MAX; i++) {  // таймеры прочих — на ход меньше
		far_t a = tb + i * sizeof b;
		far_read(a, &b, sizeof b);
		if (b.owner == BI_NONE || b.rounds < 2 || b.item >= t.n) continue;
		uint8_t bt = (uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, battle_type));
		if (bt != BT_GRENADE && bt != BT_PROXIMITYGRENADE) continue;
		b.rounds--;
		far_write(a, &b, sizeof b);
	}
	return any;
}

// ---------------------------------------------------------------- пуск ракеты (BA_LAUNCH)
// Путевые точки (BattlescapeGame::primaryAction :1437-1450, cancelCurrentAction :1352-1364, launchAction
// :1586-1596): левый щелчок по карте — точка (до waypoints оружия, у ракетницы без них — обоймы), правый —
// снять последнюю, без точек — выйти из прицела; кнопка пуска (BattlescapeState _btnLaunch: SPICONS.DAT
// кадр 0, 32x24 в правом верхнем углу карты) видна с первой точкой. На карте (Map.cpp:1071-1100) на
// клетке точки — кадр 7 CURSOR.PCK и номер (NumberText цветом blockOffset(1)) со сдвигом (2, 2), у
// следующих в той же клетке — правее на 6, после 26 — строкой ниже на 8. Метки и кнопка — спрайты поверх
// вида (bv_fx, записи TV_FX) в мировых координатах; кнопка при сдвиге камеры переставляется (bp_tick).
#define WP_CAP 9
#define IMG_PAGE (BAT_SCRATCH_PAGE + BAT_SCRATCH_N - 1)   // кадры номеров и кнопки (переписываются при показе)
#define BTN_X 288
// Память банка 42 (build.ps1 ram = #BF00; в Win1 места нет) — кроме числа точек: оно в Win1, с нулём
// при старте, и обнуляется при загрузке боя (bfx.c fx_build), чтобы bp_tick не трогал чужой бой
static uint8_t __at(0xBF00) wp_x[WP_CAP];
static uint8_t __at(0xBF09) wp_y[WP_CAP];
static uint8_t __at(0xBF12) wp_z[WP_CAP];
static uint8_t __at(0xBF1B) wp_max;
static uint8_t __at(0xBF1C) wp_page;
static int16_t __at(0xBF1E) bn_x;        // кнопка: мировые координаты
static int16_t __at(0xBF20) bn_y;
static uint8_t __at(0xBF22) img[10][TE_SIZE];   // номера 1..9 и кнопка (до #BF72)
uint8_t bp_wpn;
#define wp_n bp_wpn

static const uint8_t dg[9][5] = {        // NumberText 3x5: 1..9
	{2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
	{7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7},
};

// Номера 4x5 (цвет 16, четыре точки в строке — DMA адресует словами) и кадр 0 SPICONS.DAT — в IMG_PAGE
static void imgs(void)
{
	uint8_t b[20];
	for (uint8_t d = 0; d < 9; d++) {
		for (uint8_t r = 0; r < 5; r++) {    // маска — сдвигом переменной: «4 >> c» SDCC 4.5 считал как 4
			uint8_t g = dg[d][r], m = 4;
			for (uint8_t c = 0; c < 4; c++, m >>= 1) b[r * 4 + c] = (g & m) ? 16 : 0;
		}
		far_write(FAR(IMG_PAGE, d * 20), b, 20);
		uint8_t *te = img[d];
		te[0] = IMG_PAGE; te[1] = (uint8_t)(d * 20); te[2] = 0;
		te[3] = 1; te[4] = 5; te[5] = 0; te[6] = 0; te[7] = 4;
	}
	res_t r;
	uint8_t e6[6], *te = img[9];
	te[7] = 0;                           // нет кадра — кнопки не видно
	if (!res_find(RES_SPICONS_DAT, &r)) return;
	uint16_t nfr = far_word(r.phys);
	far_read(r.phys + 4, e6, 6);
	uint16_t sz = (uint16_t)e6[2] * e6[3];
	if (!nfr || !sz || sz > 4096) return;
	far_copy(FAR(IMG_PAGE, 256), r.phys + 4 + (uint32_t)nfr * 6 + ((uint32_t)(e6[4] | (e6[5] << 8)) << 1), sz);
	te[0] = IMG_PAGE; te[1] = 0; te[2] = 1;
	te[3] = (uint8_t)(e6[2] / 2 - 1); te[4] = e6[3]; te[5] = e6[0]; te[6] = e6[1]; te[7] = e6[2];
}

static void put(uint8_t i, int16_t x, int16_t y, const uint8_t *te)
{
	uint8_t e[4 + TE_SIZE];
	e[0] = (uint8_t)x; e[1] = (uint8_t)(x >> 8); e[2] = (uint8_t)y; e[3] = (uint8_t)(y >> 8);
	memcpy(e + 4, te, TE_SIZE);
	far_write(FAR(wp_page + 2, TV_FX + 2) + (uint16_t)i * sizeof e, e, sizeof e);
}

// Спрайтов поверх вида: по два на точку и кнопка; перерисовать прямоугольник 32x40 с мировым углом (x, y)
static void paint(int16_t x, int16_t y)
{
	uint8_t n = wp_n ? (uint8_t)(wp_n * 2 + 1) : 0;
	far_write(FAR(wp_page + 2, TV_FX), &n, 1);
	bv_fx(n, x, x + 31, y, y + 39);
}

static int16_t wx(uint8_t k) { return ((int16_t)wp_x[k] - wp_y[k]) * 16; }
static int16_t wy(uint8_t k) { return ((int16_t)wp_x[k] + wp_y[k]) * 8 - (int16_t)wp_z[k] * 24; }

// Записи точки k (метка и номер) и кнопки (последней)
static void recs(uint8_t k)
{
	uint8_t j = 0, te[TE_SIZE];
	for (uint8_t i = 0; i < k; i++) if (wp_x[i] == wp_x[k] && wp_y[i] == wp_y[k] && wp_z[i] == wp_z[k]) j++;
	far_read(FAR(wp_page + 1, TL_CURSOR + 5 * TE_SIZE), te, TE_SIZE);   // кадр 7 CURSOR.PCK
	put((uint8_t)(k * 2), wx(k), wy(k), te);
	put((uint8_t)(k * 2 + 1), wx(k) + 2 + 6 * (j & 3), wy(k) + 2 + 8 * (j >> 2), img[k]);
	put((uint8_t)(k * 2 + 2), bn_x, bn_y, img[9]);
}

static void btn_place(void)
{
	bn_x = (BTN_X - cam_x) & ~1;     // x чётный: DMA адресует словами
	bn_y = -cam_y;
}

void bp_start(uint8_t page, uint8_t unit, uint8_t right) __banked
{
	bp_clear();
	wp_page = page;
	wp_max = 0;
	bitem_t b;
	rtab_t t;
	if (!bi_hand(page, unit, right, &b) || !rtab_open(RES_RULE_ITEMS, &t) || b.item >= t.n) return;
	wp_max = (uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, waypoints));
	if (!wp_max && b.ammo < t.n) wp_max = (uint8_t)rtab_word(&t, b.ammo, offsetof(r_items_t, waypoints));
	if (wp_max > WP_CAP) wp_max = WP_CAP;    // у модов -1 — без предела; у UFO и TFTD — 9
}

void bp_clear(void) __banked
{
	uint8_t n = wp_n;
	wp_n = 0;
	if (!n) return;                      // без точек ни меток, ни кнопки на экране нет
	while (n) { n--; paint(wx(n), wy(n)); }
	paint(bn_x, bn_y);
}

uint8_t bp_click(uint8_t right, uint8_t *tx, uint8_t *ty) __banked
{
	if (right) {                         // cancelCurrentAction: последняя точка, без точек — отмена
		if (!wp_n) return 1;
		wp_n--;
		paint(wx(wp_n), wy(wp_n));
		if (!wp_n) paint(bn_x, bn_y);    // showLaunchButton(false)
		else put((uint8_t)(wp_n * 2), bn_x, bn_y, img[9]);
		return 0;
	}
	if (wp_n && cursor_x >= BTN_X && cursor_y < 24) {   // кнопка пуска (launchAction)
		*tx = wp_x[0]; *ty = wp_y[0];
		return 2;
	}
	uint8_t x, y;
	if (wp_n >= wp_max || !bv_cursor(&x, &y)) return 0;
	if (!wp_n) { imgs(); btn_place(); }
	uint8_t k = wp_n++;
	wp_x[k] = x; wp_y[k] = y; wp_z[k] = bv_level();
	recs(k);
	paint(wx(k), wy(k));
	if (!k) paint(bn_x, bn_y);
	return 0;
}

void bp_tick(void) __banked
{
	md_blink();                              // мигание полосы здоровья раненого (bmedi.c)
	if (!wp_n) return;
	int16_t ox = bn_x, oy = bn_y;
	btn_place();
	if (ox == bn_x && oy == bn_y) return;
	put((uint8_t)(wp_n * 2), bn_x, bn_y, img[9]);
	paint(ox, oy);
	paint(bn_x, bn_y);
}

uint8_t ba_fill(const bashot_t *q, fu_t *f, shot_t *s) __banked;   // bact.c

// Полёт (ProjectileFlyBState::init :191-207, think :535-548): отрезок за отрезком по точкам, до первой
// — от бойца; дошёл до точки, ни во что не попав, — следующий отрезок из её окрестности
// (getPosition(-1)); последний продлевается за точку и где-то кончается — там взрыв (bp_shot).
// Камера идёт за ракетой (Map.cpp:531-600); точек больше одной — после полёта не возвращается (:472)
void bp_launch(const bashot_t *a) __banked
{
	fu_t f[MAX_BUNITS];
	shot_t s;
	int16_t o[3];
	uint8_t n = wp_n, me = a->shooter;
	if (n > 1) fx_cam(FC_DROP);
	bp_clear();
	ba_fill(a, f, &s);
	s.acc = far_byte(UNITS_FAR + (uint16_t)me * sizeof(unit_t) + offsetof(unit_t, faction)) == FACTION_PLAYER ? 60 : 55;
	for (uint8_t k = 0; k < n; k++) {
		uint8_t fl = k + 1 == n;
		if (k && wp_x[k] == wp_x[k - 1] && wp_y[k] == wp_y[k - 1] && wp_z[k] == wp_z[k - 1]) fl |= 2;
		s.shooter = me;
		s.tx = wp_x[k]; s.ty = wp_y[k]; s.tz = wp_z[k];
		int8_t r = fire_launch(&s, f, k ? o : 0, fl);
		fxshot_t x;                          // камера идёт за ракетой сама (bfx.c follow)
		x.page = a->page; x.shooter = me; x.sz = a->sz; x.weapon = a->weapon; x.ammo = a->ammo;
		x.ox = s.ox; x.oy = s.oy; x.oz = s.oz; x.ex = s.vx; x.ey = s.vy; x.ez = s.vz;
		fx_shot(&x);
		if (r != V_EMPTY) break;
		o[0] = s.px; o[1] = s.py; o[2] = s.pz;
	}
	bp_shot(a, &s);
}
