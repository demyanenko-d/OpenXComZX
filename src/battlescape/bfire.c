// Выстрел (банк 35): траектория в вокселях и урон — порт Projectile::calculateTrajectory /
// applyAccuracy (REF/OpenXcom/src/Battlescape/Projectile.cpp:120, :334), TileEngine::getOriginVoxel
// (TileEngine.cpp:3139), calculateLine в вокселях (:2225) с voxelCheck (:2525), TileEngine::hit (:1106)
// и BattleUnit::damage (REF/OpenXcom/src/Savegame/BattleUnit.cpp:1096).
// Воксель — 16x16x24 на клетку, слой маски — 2 вокселя высоты; маски — LOFTEMPS (слово на строку,
// бит 15 - x). Продление линии за цель (extendLine) сделано без тригонометрии: вектор на цель
// умножается так, чтобы длинная ось стала 2048 вокселей — направление то же, линия уходит за карту.
// Чем у нас проще: цель-юнит — середина его роста (canTargetUnit перебирает видимые точки);
// гравилифт в voxelCheck и смертельные раны в damage — позже.
#include <stdint.h>
#include <string.h>
#include "far.h"
#include "pages.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "pathfind.h"
#include "loader.h"
#include "bmenu.h"
#include "units.h"
#include "bfire.h"

// Память банка (build.ps1 ram = #BC00; с #BEB0 — аптечка, bmedi.c): z -> этаж и слой маски, маски юнитов
static uint8_t __at(0xBC00) zlev[256];
static uint8_t __at(0xBD00) zlay[256];
static uint8_t __at(0xBE00) uloft[40][4];

static const shot_t *S;
static const fu_t *U;
static far_t lofts;                      // LOFTEMPS
static int16_t c_x = -1, c_y, c_z;       // кэш клетки voxelCheck
// Две последние основные точки линии (траектория calculateLine; у дуги — через все отрезки):
// предмет падает в точку перед ударом (Projectile::ItemDropVoxelOffset = -2). h_cont — первая
// точка отрезка уже учтена (конец прошлого)
static int16_t __at(0xBEA0) h_x[2];
static int16_t __at(0xBEA4) h_y[2];
static int16_t __at(0xBEA8) h_z[2];
static uint8_t __at(0xBEAC) h_cont;
static uint8_t c_part[4], c_unit;
static uint8_t __at(0xBEC0) c_lay;       // слой, для которого взяты c_lf (#FF — нет; сбрасывает смена клетки)
static uint8_t __at(0xBED0) ucol[10];   // столбцы x и ряды y с живыми юнитами (бит на столбец, до 80) — fire_setup
static uint8_t __at(0xBEDA) urow[10];
static int16_t __at(0xBEC6) c_tzb;      // нижний воксель юнита клетки кэша (c_unit)
static uint8_t __at(0xBEC1) c_lf[4];     // маски LOFT частей клетки кэша на слое c_lay (0 — части нет)
static int8_t c_tl;                      // T_Level клетки (Tile::getTerrainLevel)

static far_t cell_at(uint8_t x, uint8_t y, uint8_t z)
{
	return S->cells + ((uint32_t)((uint16_t)z * S->sy + y) * S->sx + x) * 4;
}

// Tile::getTerrainLevel: меньший T_Level пола и объекта
static int8_t tlevel(const uint8_t *c)
{
	int8_t a = c[0] ? (int8_t)far_byte(FAR(S->page, PF_TLEVEL) + c[0]) : 0;
	if (c[3]) { int8_t b = (int8_t)far_byte(FAR(S->page, PF_TLEVEL) + c[3]); if (b < a) a = b; }
	return a;
}

// Юнит в клетке (у крупного — любая из четырёх)
static const uint8_t bitv[8] = { 1, 2, 4, 8, 16, 32, 64, 128 };

static uint8_t unit_in(uint8_t x, uint8_t y, uint8_t z)
{
	// в столбце или ряду никого — без перебора
	if (x >= 80 || y >= 80 || !(ucol[x >> 3] & bitv[x & 7]) || !(urow[y >> 3] & bitv[y & 7])) return 0xFF;
	for (uint8_t i = 0; i < S->n; i++) {
		const fu_t *u = &U[i];
		if (!(u->flags & FU_ALIVE) || u->z != z) continue;
		uint8_t s = (u->flags & FU_BIG) ? 2 : 1;
		if (x >= u->x && x < u->x + s && y >= u->y && y < u->y + s) return i;
	}
	return 0xFF;
}

static uint8_t mask_bit(uint8_t loft, uint8_t row, uint8_t col)
{
	uint16_t w = far_word(lofts + ((uint16_t)loft * 16 + row) * 2);
	return (w >> (15 - col)) & 1;
}

// TileEngine::voxelCheck
static int8_t vcheck(int16_t x, int16_t y, int16_t z, uint8_t exclude)
{
	if (x < 0 || y < 0 || z < 0 || z > 255) return V_OUTOFBOUNDS;
	uint8_t tx = (uint8_t)(x >> 4), ty = (uint8_t)(y >> 4), tz = zlev[z];
	if ((x >> 4) >= S->sx || (y >> 4) >= S->sy || tz >= S->sz) return V_OUTOFBOUNDS;
	if (tx != c_x || ty != c_y || tz != c_z) {
		c_x = tx; c_y = ty; c_z = tz;
		c_lay = 0xFF;
		far_read(cell_at(tx, ty, tz), c_part, 4);
		c_tl = tlevel(c_part);
		c_unit = unit_in(tx, ty, tz);
		// голова юнита снизу торчит в клетку без пола
		if (c_unit == 0xFF && tz && (!c_part[0] || (far_byte(FAR(S->page, PF_FLAGS) + c_part[0]) & 1)))
			c_unit = unit_in(tx, ty, tz - 1);
		if (c_unit != 0xFF) {            // нижний воксель юнита (без парения) — раз на клетку
			const fu_t *u = &U[c_unit];
			uint8_t pc[4];
			far_read(cell_at(u->x, u->y, u->z), pc, 4);
			c_tzb = (int16_t)u->z * 24 - tlevel(pc);
		}
	}
	uint8_t lay = zlay[z], col = (uint8_t)(x & 15), row = (uint8_t)(y & 15), cl = c_lay;
	if (lay != cl) {                     // номера масок — раз на клетку и слой: вдоль линии они те же
		c_lay = lay;
		for (uint8_t i = 0; i < 4; i++) {
			uint8_t p = c_part[i];
			c_lf[i] = p ? far_byte(FAR(S->page + 2, TV_LOFT) + (uint16_t)p * 12 + lay) : 0;
		}
	}
	for (uint8_t i = 0; i < 4; i++) {
		uint8_t lf = c_lf[i];
		if (lf && mask_bit(lf, row, col)) return (int8_t)i;
	}
	uint8_t ui = c_unit;
	if (ui != 0xFF && ui != exclude) {
		const fu_t *u = &U[ui];
		int16_t tzb = c_tzb;
		if (z > tzb && z <= tzb + u->height) {
			uint8_t part = 0;
			if (u->flags & FU_BIG) {
				static const uint8_t parts[4] = { 1, 0, 3, 2 };
				part = parts[(tx - u->x) + (ty - u->y) * 2];
			}
			if (mask_bit(uloft[ui][part], row, col)) return V_UNIT;
		}
	}
	return V_EMPTY;
}

static int16_t iabs(int16_t v) { return v < 0 ? -v : v; }

// calculateLine в вокселях: шаг по длинной оси, проверка и в промежуточных точках диагоналей;
// вернёт тип первого непустого вокселя, точка — в s->vx..vz
static int8_t trace(shot_t *s, int16_t x0, int16_t y0, int16_t z0, int16_t x1, int16_t y1, int16_t z1)
{
	int16_t t;
	uint8_t sxy = iabs(y1 - y0) > iabs(x1 - x0);
	if (sxy) { t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; }
	uint8_t sxz = iabs(z1 - z0) > iabs(x1 - x0);
	if (sxz) { t = x0; x0 = z0; z0 = t; t = x1; x1 = z1; z1 = t; }
	int16_t dx = iabs(x1 - x0), dy = iabs(y1 - y0), dz = iabs(z1 - z0);
	int16_t dxy = dx / 2, dxz = dx / 2;
	int8_t stx = x0 > x1 ? -1 : 1, sty = y0 > y1 ? -1 : 1, stz = z0 > z1 ? -1 : 1;
	int16_t y = y0, z = z0;
	c_x = -1;
	for (int16_t x = x0;; x += stx) {
		for (uint8_t k = 0; k < 3; k++) {    // точка и промежуточные после шага по y и по z
			if (k == 1) { dxy -= dy; dxz -= dz; if (dxy >= 0) continue; y += sty; dxy += dx; }
			if (k == 2) { if (dxz >= 0) continue; z += stz; dxz += dx; }
			int16_t cx = x, cy = y, cz = z;
			if (sxz) { t = cx; cx = cz; cz = t; }
			if (sxy) { t = cx; cx = cy; cy = t; }
			if (!k) {
				if (!h_cont) {
					h_x[0] = h_x[1]; h_y[0] = h_y[1]; h_z[0] = h_z[1];
					h_x[1] = cx; h_y[1] = cy; h_z[1] = cz;
				}
				h_cont = 0;
			}
			int8_t r = vcheck(cx, cy, cz, s->shooter);
			if (r != V_EMPTY) { s->vx = cx; s->vy = cy; s->vz = cz; return r; }
		}
		if (x == x1) break;
	}
	s->vx = x1; s->vy = y1; s->vz = z1;
	return V_EMPTY;
}

static uint16_t isqrt(uint32_t v)
{
	uint16_t r = 0;
	for (uint16_t b = 0x8000; b; b >>= 1) {
		uint16_t t = r | b;
		if ((uint32_t)t * t <= v) r = t;
	}
	return r;
}

static const uint8_t dir_xs[8] = { 8, 14, 15, 15, 8, 1, 1, 1 };   // getOriginVoxel dirXshift
static const uint8_t dir_ys[8] = { 1, 1, 8, 15, 15, 15, 8, 1 };

uint8_t fire_setup(shot_t *s, const fu_t *u) __banked
{
	rtab_t t;
	res_t lr;
	S = s; U = u;
	s->hit = 0xFF;
	s->res = V_EMPTY;
	if (!res_find(RES_LOFTEMPS, &lr)) return 0;
	lofts = lr.phys;
	{                                    // этаж и слой маски вокселя по высоте — счётчиком, без 512 делений
		uint8_t lv = 0, r = 0;
		for (uint16_t z = 0; z < 256; z++) {
			zlev[z] = lv; zlay[z] = (uint8_t)(r >> 1);
			if (++r == 24) { r = 0; lv++; }
		}
	}
	memset(ucol, 0, sizeof ucol);
	memset(urow, 0, sizeof urow);
	for (uint8_t i = 0; i < s->n; i++) {
		if (!(u[i].flags & FU_ALIVE)) continue;
		for (uint8_t k = 0; k < ((u[i].flags & FU_BIG) ? 2 : 1); k++) {
			uint8_t x = (uint8_t)(u[i].x + k);
			uint8_t y = (uint8_t)(u[i].y + k);
			if (x < 80) ucol[x >> 3] |= bitv[x & 7];
			if (y < 80) urow[y >> 3] |= bitv[y & 7];
		}
	}
	if (rtab_open(RES_RULE_ARMORS, &t))  // маски юнитов: loftempsSet брони (у крупного — по четверти)
		for (uint8_t i = 0; i < s->n; i++) {
			r_armors_t a;
			int16_t l[4] = { 0, 0, 0, 0 };
			if (u[i].armor < t.n) {
				rtab_get(&t, u[i].armor, &a);
				uint8_t k = a.loftemps_set.n > 4 ? 4 : a.loftemps_set.n;
				if (k) rtab_tail(&t, a.loftemps_set.off, l, (uint16_t)k * 2);
				for (uint8_t j = k; j < 4; j++) l[j] = l[0];
			}
			for (uint8_t j = 0; j < 4; j++) uloft[i][j] = (uint8_t)l[j];
		}
	const fu_t *me = &u[s->shooter];
	uint8_t sz = (me->flags & FU_BIG) ? 2 : 1, c[4];
	// TileEngine::getOriginVoxel
	far_read(cell_at(me->x, me->y, me->z), c, 4);
	int16_t ox = (int16_t)me->x * 16, oy = (int16_t)me->y * 16;
	int16_t oz = (int16_t)me->z * 24 - tlevel(c) + me->height - (s->action == BA_THROW ? 3 : 4);
	if (oz >= ((int16_t)me->z + 1) * 24) {
		uint8_t a[4] = { 0, 0, 0, 0 };
		if (me->z + 1 < s->sz) far_read(cell_at(me->x, me->y, me->z + 1), a, 4);
		if (!(me->z + 1 < s->sz && (!a[0] || (far_byte(FAR(s->page, PF_FLAGS) + a[0]) & 1)))) {
			while (oz >= ((int16_t)me->z + 1) * 24) oz--;
			oz -= 4;
		}
	}
	s->ox = ox + dir_xs[s->dir & 7] * sz; s->oy = oy + dir_ys[s->dir & 7] * sz; s->oz = oz;
	return 1;
}

void fire_spread(int16_t acc, int16_t dx, int16_t dy, int16_t dz, int16_t *x, int16_t *y, int16_t *z) __banked
{
	int16_t xd = iabs(dx), yd = iabs(dy), zd = iabs(dz), xys, zs;
	xys = xd / 2 <= yd ? xd / 4 + yd : (xd + yd) / 2;
	zs = xys <= zd ? xys / 2 + zd : xys + zd / 2;
	int16_t dev = (int16_t)rng_range(0, 100) - acc;
	dev += dev >= 0 ? 50 : 10;
	dev = (int16_t)((int32_t)zs * dev / 200);
	if (dev < 1) dev = 1;
	*x += (int16_t)rng_range(0, (uint16_t)dev) - dev / 2;
	*y += (int16_t)rng_range(0, (uint16_t)dev) - dev / 2;
	*z += (int16_t)rng_range(0, (uint16_t)(dev / 2)) / 2 - dev / 8;
}

static int8_t fly(shot_t *s, const r_items_t *wp, int16_t tx, int16_t ty, int16_t tz, uint8_t ext);

int8_t fire_shot(shot_t *s, const fu_t *u) __banked
{
	rtab_t t;
	r_items_t w;
	uint8_t c[4];
	if (!fire_setup(s, u) || !rtab_open(RES_RULE_ITEMS, &t) || s->weapon >= t.n) return V_EMPTY;
	rtab_get(&t, s->weapon, &w);
	// цель: юнит — середина его роста, иначе объект, стены, пол (ProjectileFlyBState::init)
	far_read(cell_at(s->tx, s->ty, s->tz), c, 4);
	int16_t tx = (int16_t)s->tx * 16 + 8, ty = (int16_t)s->ty * 16 + 8, tz = (int16_t)s->tz * 24;
	uint8_t tu = unit_in(s->tx, s->ty, s->tz);
	if (tu != 0xFF && tu != s->shooter) {
		tz += -tlevel(c) + u[tu].height / 2;
		if (u[tu].flags & FU_BIG) { tx = (int16_t)u[tu].x * 16 + 16; ty = (int16_t)u[tu].y * 16 + 16; }
	} else if (c[3]) tz += 10;
	else if (c[2]) { ty -= 8; tz += 9; }
	else if (c[1]) { tx -= 8; tz += 9; }
	else tz += 2;
	return fly(s, &w, tx, ty, tz, 1);
}

// Пуск ракеты, один отрезок (ProjectileFlyBState::init :191-207, Projectile::calculateTrajectory
// :185-208): цель — середина клетки s->tx.. на 4 выше (fl & 2 — две точки в одной клетке: пол, на 10
// ниже середины), меткость — s->acc (у игрока 60, у пришельцев 55); продление за цель — только на
// последнем отрезке (fl & 1). Первый отрезок — от бойца (getOriginVoxel), следующие — из o[0..2]
// (точка прошлого отрезка getPosition(-1)), и в самого стрелка уже можно попасть
int8_t fire_launch(shot_t *s, const fu_t *u, const int16_t *o, uint8_t fl) __banked
{
	rtab_t t;
	r_items_t w;
	if (!fire_setup(s, u) || !rtab_open(RES_RULE_ITEMS, &t) || s->weapon >= t.n) return V_OUTOFBOUNDS;
	rtab_get(&t, s->weapon, &w);
	if (o) { s->ox = o[0]; s->oy = o[1]; s->oz = o[2]; s->shooter = 0xFF; }
	return fly(s, &w, (int16_t)s->tx * 16 + 8, (int16_t)s->ty * 16 + 8,
		   (int16_t)s->tz * 24 + 12 + ((fl & 2) ? -10 : 4), fl & 1);
}

// Projectile::applyAccuracy (:334-415) и calculateLine: разброс от точки вылета s->ox.. к цели (tx..),
// продление за цель (ext), линия до первого непустого вокселя
static int8_t fly(shot_t *s, const r_items_t *wp, int16_t tx, int16_t ty, int16_t tz, uint8_t ext)
{
	int16_t ox = s->ox, oy = s->oy, oz = s->oz;
	uint8_t mn = wp->min_range, am = wp->aim_range, dr = wp->dropoff;
	// Projectile::applyAccuracy: дальность сверх aimRange (и ближе minRange) снижает меткость на
	// dropoff % за клетку; разброс растёт с расстоянием, промах — заметно шире
	int16_t dx = tx - ox, dy = ty - oy, dz = tz - oz;
	uint16_t rd = isqrt((uint32_t)((int32_t)dx * dx + (int32_t)dy * dy));   // в вокселях
	int16_t acc = s->acc, mod = 0;
	if (s->action != BA_THROW && s->action != BA_HIT) {
		if (rd < (uint16_t)mn * 16) mod = (int16_t)((uint16_t)dr * ((uint16_t)mn * 16 - rd) / 16);
		else if (rd > (uint16_t)am * 16) mod = (int16_t)((uint32_t)dr * (rd - (uint16_t)am * 16) / 16);
		acc -= mod;
		if (acc < 0) acc = 0;
	}
	fire_spread(acc, dx, dy, dz, &tx, &ty, &tz);
	if (ext) {                           // extendLine: тот же вектор, длинная ось — 2048 вокселей
		dx = tx - ox; dy = ty - oy; dz = tz - oz;
		int16_t m = iabs(dx) > iabs(dy) ? iabs(dx) : iabs(dy);
		if (iabs(dz) > m) m = iabs(dz);
		if (!m) m = 1;
		tx = ox + (int16_t)((int32_t)dx * 2048 / m);
		ty = oy + (int16_t)((int32_t)dy * 2048 / m);
		tz = oz + (int16_t)((int32_t)dz * 2048 / m);
	}
	h_cont = 0;                          // основные точки линии: с точки вылета
	h_x[1] = ox; h_y[1] = oy; h_z[1] = oz;
	s->res = trace(s, ox, oy, oz, tx, ty, tz);
	// getPosition(-2): у calculateLine точка удара записана дважды (TileEngine.cpp:2294-2308) —
	// значит, основная точка перед последней основной (h_*[0])
	s->px = h_x[0]; s->py = h_y[0]; s->pz = h_z[0];
	if (s->res == V_UNIT) s->hit = c_unit;
	return s->res;
}

// ---------------------------------------------------------------- отрезок дуги броска
int8_t fire_line(const int16_t *p, uint8_t first, int16_t *land) __banked
{
	if (first) { h_x[0] = h_x[1] = p[0]; h_y[0] = h_y[1] = p[1]; h_z[0] = h_z[1] = p[2]; }
	h_cont = 1;
	int8_t r = trace((shot_t *)S, p[0], p[1], p[2], p[3], p[4], p[5]);
	land[0] = h_x[0]; land[1] = h_y[0]; land[2] = h_z[0];
	return r;
}

// ---------------------------------------------------------------- урон
#define DT_HE 3
#define DT_IN 2
#define DT_STUN 6
#define DT_SMOKE 9

uint8_t fire_damage(dmg_t *d) __banked
{
	rtab_t t;
	r_armors_t a;
	// TileEngine::hit: мощность ±DAMAGE_RANGE (difficulty.rul: UFO 100 %, TFTD 50 %; взрыв — 50 %)
	uint8_t rng = d->type == DT_HE || res_game() == 2 ? 50 : 100;
	int16_t power = (int16_t)rng_range((uint16_t)((uint32_t)d->power * (100 - rng) / 100), (uint16_t)((uint32_t)d->power * (100 + rng) / 100));
	if (power <= 0) return 0;
	uint8_t type = d->type;
	if (rtab_open(RES_RULE_ARMORS, &t) && d->armor_rule < t.n) {   // Armor::getDamageModifier
		rtab_get(&t, d->armor_rule, &a);
		if (type < a.damage_modifier.n) {
			int16_t m;
			rtab_tail(&t, a.damage_modifier.off + type * 2, &m, 2);
			power = (int16_t)((int32_t)power * m / 100);
		}
	}
	if (type == DT_SMOKE) type = DT_STUN;
	d->mor = 0;
	// сторона: относительное направление на точку попадания минус направление юнита
	uint8_t side = 0;                    // SIDE_FRONT, LEFT 1, RIGHT 2, REAR 3, UNDER 4
	uint8_t part = 1;                    // BODYPART_HEAD 0, TORSO 1, RIGHTARM 2, LEFTARM 3, RIGHTLEG 4, LEFTLEG 5
	if (!d->rx && !d->ry && !d->rz) side = 4;
	else {
		int16_t ax = iabs(d->rx), ay = iabs(d->ry);
		uint8_t rel;
		if (ay > ax * 2) rel = 8 + 4 * (d->ry > 0);
		else if (ax > ay * 2) rel = 10 + 4 * (d->rx < 0);
		else rel = d->rx < 0 ? (d->ry > 0 ? 13 : 15) : (d->ry > 0 ? 11 : 9);
		switch ((uint8_t)(rel - d->dir) & 7) {
		case 0: side = 0; break;
		case 1: side = rng_range(0, 2) < 2 ? 0 : 2; break;
		case 2: side = 2; break;
		case 3: side = rng_range(0, 2) < 2 ? 3 : 2; break;
		case 4: side = 3; break;
		case 5: side = rng_range(0, 2) < 2 ? 3 : 1; break;
		case 6: side = 1; break;
		default: side = rng_range(0, 2) < 2 ? 0 : 1; break;
		}
		// часть тела (BattleUnit::damage :1154-1176): выше роста — голова, выше 4 — руки или торс,
		// ниже — ноги (спереди и сзади — случайная)
		if (d->rz >= d->height) part = 0;
		else if (d->rz > 4) part = side == 1 ? 3 : side == 2 ? 2 : 1;
		else part = side == 1 ? 5 : side == 2 ? 4 : (uint8_t)rng_range(4, 5);
	}
	power -= d->armor[side];
	if (power <= 0) return 0;
	if (type == DT_STUN) {
		uint16_t s = d->stun + power;
		d->stun = s > 255 ? 255 : (uint8_t)s;
	} else {
		d->hp = power >= d->hp ? 0 : (uint8_t)(d->hp - power);
		if (type != DT_IN) {                 // обычное оружие ещё и оглушает
			uint16_t s = d->stun + rng_range(0, (uint16_t)(power / 4));
			d->stun = s > 255 ? 255 : (uint8_t)s;
			if (d->wu < MAX_UNITS) {         // смертельные раны (:1204-1211): шанс — мощность из 11
				far_t wa = WOUNDS_AT(d->page, d->wu) + part;
				uint8_t w = far_byte(wa);
				if ((int16_t)rng_range(0, 10) < power) { w += (uint8_t)rng_range(1, 3); far_write(wa, &w, 1); }
				d->mor = w;                  // moraleChange(-раны части)
			}
		}
		int16_t na = (int16_t)d->armor[side] - power / 10 - 1;   // броня изнашивается
		d->armor[side] = na < 0 ? 0 : (uint8_t)na;
	}
	return power > 255 ? 255 : (uint8_t)power;
}
