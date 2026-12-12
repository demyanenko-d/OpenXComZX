// Огонь и дым в бою (банк 17): клетки с огнём и дымом — списком в памяти банка (Tile::_fire, _smoke,
// _overlaps, _animationOffset), не полем на всю карту: горит и дымит обычно десяток-другой клеток.
// Источники (TileEngine::explode, TileEngine.cpp:1361-1393): дымовая граната (DT_SMOKE) — дым 7..15 в
// клетке без дыма больше 10 и не внутри сплошного объекта; зажигательное (DT_IN) — огонь fuel + 1 и
// дым 15 - flammable / 10 (1..12) в клетке с полом или объектом, юнит в ней загорается.
// Каждый ход (SavedBattleGame::prepareNewTurn, :1366-1510; Tile::prepareNewTurn, Tile.cpp:813-861):
// огонь гаснет на 1 и поджигает соседей по четырём сторонам (Tile::ignite), догоревший сносит объект
// и пол клетки; дым тает на 1 и расползается, дым огня поднимается этажом выше; дым и огонь бьют
// стоящих в клетке. Горящий юнит (BattleUnit::_fire) в начале своего хода теряет 5..10 здоровья.
// Стены между клетками (horizontalBlockage) — упрощённо: западная или северная стена с блокировкой
// дыма (smokeBlockage MCD) не пропускает ни огонь, ни дым.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "units.h"
#include "loader.h"
#include "mapgen.h"
#include "bact.h"
#include "bsmoke.h"
#include "sfx.h"
#include "pathfind.h"
#include "bfx.h"
#include "bview.h"

extern uint8_t nunits;                   // scr_battle.c (Win1)

#define DT_IN    2
#define DT_SMOKE 9

typedef struct { uint8_t x, y, z, fire, smoke, ov; } fs_t;   // ov: число наложений этого хода (биты 0-3),
                                                             //   сдвиг кадра анимации (биты 4-5)
#define FS_MAX 150
static fs_t __at(0xB800) fs[FS_MAX];         // до #BB84
static uint8_t __at(0xBB90) fs_n;
static uint8_t __at(0xBB9F) fs_page;         // рабочая страница боя (в сохранение не идёт: bsave.c)
static uint8_t __at(0xBBA0) uf[MAX_BUNITS];  // горит юнит: ходов (BattleUnit::_fire), до #BBC8

void fs_reset(uint8_t page) __banked
{
	fs_n = 0;
	fs_page = page;
	memset(uf, 0, sizeof uf);
}

uint8_t fs_count(void) __banked
{
	return fs_n;
}

uint8_t fs_at(uint8_t k, uint8_t *e) __banked
{
	if (k >= fs_n) return 0;
	memcpy(e, &fs[k], sizeof(fs_t));
	return 1;
}

// Дым для обзора (vision.c, TileEngine::visible :430-447): клетки без огня с дымом от 3 — по 3 байта:
// x, y, z | (дым / 3) << 3. Видимость юнита теряет дым / 3 на каждый воксель линии в такой клетке
uint8_t fs_vis(uint8_t *d, uint8_t max) __banked
{
	uint8_t n = 0;
	for (uint8_t k = 0; k < fs_n && n < max; k++) {
		const fs_t *f = &fs[k];
		uint8_t w = (uint8_t)(f->smoke / 3);
		if (f->fire || !w) continue;
		if (w > 31) w = 31;
		*d++ = f->x; *d++ = f->y; *d++ = (uint8_t)(f->z | (w << 3));
		n++;
	}
	return n;
}

static fs_t *find(uint8_t x, uint8_t y, uint8_t z)
{
	for (uint8_t k = 0; k < fs_n; k++)
		if (fs[k].x == x && fs[k].y == y && fs[k].z == z) return &fs[k];
	return 0;
}

uint8_t fs_fire_at(uint8_t x, uint8_t y, uint8_t z) __banked
{
	const fs_t *f = find(x, y, z);
	return f && f->fire;
}

static fs_t *add(uint8_t x, uint8_t y, uint8_t z)
{
	fs_t *f = find(x, y, z);
	if (f || fs_n >= FS_MAX) return f;
	f = &fs[fs_n++];
	f->x = x; f->y = y; f->z = z; f->fire = f->smoke = f->ov = 0;
	return f;
}

static uint8_t prop(uint8_t part, uint8_t k)
{
	return far_byte(FAR(fs_page + 2, TV_PROPS) + (uint16_t)part * TV_PSIZE + k);
}

static void cell(uint8_t x, uint8_t y, uint8_t z, uint8_t *c)
{
	far_read(mapgen_cells() + ((uint32_t)((uint16_t)z * mapgen_sy() + y) * mapgen_sx() + x) * 4, c, 4);
}

// Tile::getFlammability / getFuel: меньшая горючесть и больший запас горения частей клетки
static void burn_props(const uint8_t *c, uint8_t *flam, uint8_t *fuel)
{
	*flam = 255; *fuel = 0;
	for (uint8_t k = 0; k < 4; k++) {
		if (!c[k]) continue;
		uint8_t f = prop(c[k], 3), u = prop(c[k], 8);
		if (f < *flam) *flam = f;
		if (u > *fuel) *fuel = u;
	}
}

static uint8_t clamp15(int16_t v, uint8_t lo, uint8_t hi)
{
	return v < lo ? lo : v > hi ? hi : (uint8_t)v;
}

static void set_fire(fs_t *f, uint8_t fire, uint8_t smoke)
{
	f->fire = fire; f->smoke = smoke;
	f->ov = (uint8_t)((f->ov & 15) | (rng_range(0, 3) << 4));
}

// Юнит в клетке (#FF — нет): живой, клетка — его (у 2x2 — любая из четырёх)
static uint8_t unit_at(uint8_t x, uint8_t y, uint8_t z)
{
	for (uint8_t i = 0; i < nunits; i++) {
		unit_t u;
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, 16);
		if (!u.alive || u.z != z) continue;
		if ((uint8_t)(x - u.x) < u.size && (uint8_t)(y - u.y) < u.size) return i;
	}
	return 0xFF;
}

// Armor::getDamageModifier: процент (100 — без поправки)
static int16_t dmg_mod(uint16_t armor, uint8_t type)
{
	rtab_t t;
	r_armors_t a;
	int16_t m = 100;
	if (rtab_open(RES_RULE_ARMORS, &t) && armor < t.n) {
		rtab_get(&t, armor, &a);
		if (type < a.damage_modifier.n) rtab_tail(&t, a.damage_modifier.off + type * 2, &m, 2);
	}
	return m;
}

void fs_explode(uint8_t x, uint8_t y, uint8_t z, uint8_t type) __banked
{
	uint8_t c[4];
	cell(x, y, z, c);
	if (type == DT_SMOKE) {
		// дым взрыва держится 6..14 ходов (мощность дымовой гранаты — 60); не в клетке со сплошным объектом
		fs_t *f = find(x, y, z);
		if ((f && f->smoke >= 10) || (c[3] && (int8_t)far_byte(FAR(fs_page, PF_TLEVEL) + c[3]) <= -24)) return;
		if (!f) f = add(x, y, z);
		if (f) set_fire(f, 0, (uint8_t)rng_range(7, 15));
		return;
	}
	if (type != DT_IN || !(c[0] | c[1] | c[2] | c[3])) return;   // isVoid
	if (c[0] || c[3]) {
		fs_t *f = find(x, y, z);
		if (!f || !f->fire) {
			uint8_t flam, fuel;
			burn_props(c, &flam, &fuel);
			if (!f) f = add(x, y, z);
			if (f) set_fire(f, (uint8_t)(fuel + 1 > 15 ? 15 : fuel + 1), clamp15(15 - flam / 10, 1, 12));
		}
	}
	uint8_t u = unit_at(x, y, z);                // юнит загорается: 0..5 · модификатор ходов
	if (u != 0xFF) {
		int16_t m = dmg_mod(far_word(UNITS_FAR + (uint16_t)u * sizeof(unit_t) + offsetof(unit_t, armor_rule)), DT_IN);
		if (m > 0) {
			uint8_t bt = (uint8_t)rng_range(0, (uint16_t)(5 * m / 100));
			if (uf[u] < bt) uf[u] = bt;
		}
	}
}

// Между соседними клетками по стороне dir (0 север, 2 восток, 4 юг, 6 запад) стена, держащая дым
static uint8_t blocked(uint8_t x, uint8_t y, uint8_t z, uint8_t dir, uint8_t *nx, uint8_t *ny)
{
	int8_t dx = dir == 2 ? 1 : dir == 6 ? -1 : 0, dy = dir == 0 ? -1 : dir == 4 ? 1 : 0;
	int16_t tx = (int16_t)x + dx, ty = (int16_t)y + dy;
	if (tx < 0 || ty < 0 || tx >= (int16_t)mapgen_sx() || ty >= (int16_t)mapgen_sy()) return 1;
	*nx = (uint8_t)tx; *ny = (uint8_t)ty;
	uint8_t c[4];
	if (dir == 0) { cell(x, y, z, c); return c[2] && prop(c[2], 7); }        // северная стена своей клетки
	if (dir == 6) { cell(x, y, z, c); return c[1] && prop(c[1], 7); }        // западная своей
	cell(*nx, *ny, z, c);                                                     // восток — западная соседа,
	return dir == 2 ? c[1] && prop(c[1], 7) : c[2] && prop(c[2], 7);          //   юг — северная соседа
}

// Tile::ignite: шанс power - flammable / 10 + 15 %, если есть чему гореть
static uint8_t ignite(uint8_t x, uint8_t y, uint8_t z, uint8_t power)
{
	uint8_t c[4], flam, fuel;
	cell(x, y, z, c);
	burn_props(c, &flam, &fuel);
	if (flam == 255 || !fuel) return 0;
	int16_t p = (int16_t)power - flam / 10 + 15;
	if (p <= 0 || !rng_percent((uint8_t)(p > 100 ? 100 : p))) return 0;
	fs_t *f = find(x, y, z);
	if (f && f->fire) return 0;
	if (!f) f = add(x, y, z);
	if (!f) return 0;
	set_fire(f, (uint8_t)(fuel + 1 > 15 ? 15 : fuel + 1), (uint8_t)(15 - clamp15(flam / 10, 1, 12)));
	f->ov = (uint8_t)((f->ov & 0xF0) | 1);
	return 1;
}

// Tile::addSmoke
static void add_smoke(uint8_t x, uint8_t y, uint8_t z, uint8_t smoke)
{
	fs_t *f = find(x, y, z);
	if (f && f->fire) return;
	if (!f) f = add(x, y, z);
	if (!f) return;
	uint8_t ov = f->ov & 15;
	int16_t s = (int16_t)f->smoke + smoke;
	f->smoke = ov ? (uint8_t)(s > 255 ? 255 : s) : clamp15(s, 1, 15);
	f->ov = (uint8_t)((rng_range(0, 3) << 4) | (ov < 15 ? ov + 1 : 15));
}

// Удар огнём или дымом по юниту u без брони (damage(..., ignoreArmor = true)): здоровье или оглушение
static void hurt(uint8_t u, uint8_t power, uint8_t type, uint8_t n)
{
	unit_t v;
	far_t a = UNITS_FAR + (uint16_t)u * sizeof v;
	far_read(a, &v, sizeof v);
	if (!v.alive) return;
	int16_t p = (int16_t)((int32_t)power * dmg_mod(v.armor_rule, type) / 100);
	if (p <= 0) return;
	if (type == DT_SMOKE) { uint16_t s = v.stun + p; v.stun = s > 255 ? 255 : (uint8_t)s; }
	else v.hp = p >= v.hp ? 0 : (uint8_t)(v.hp - p);
	uint8_t out = !v.hp || v.stun >= v.hp;
	if (out) v.alive = 0;
	far_write(a, &v, sizeof v);
	if (out) {
		if (!v.hp) ba_morale(u, 0xFF, n);
		ba_kill(fs_page, u, n, type);
	}
}

uint8_t fs_turn(uint8_t n) __banked
{
	if (!fs_n) return 0;
	uint8_t n0 = fs_n;
	// огонь: гаснет на ход и поджигает соседей; догоревший сносит объект и пол (у нас — гаснет)
	for (uint8_t k = 0; k < n0; k++) {
		fs_t *f = &fs[k];
		if (!f->fire || (f->ov & 15)) continue;
		f->fire--;
		if (f->fire) {
			for (uint8_t d = 0; d <= 6; d += 2) {
				uint8_t nx, ny;
				if (!blocked(f->x, f->y, f->z, d, &nx, &ny)) ignite(nx, ny, f->z, fs[k].smoke);
			}
		} else f->smoke = 0;
	}
	// дым: тает и расползается; у огня — вверх (пола выше нет) и в стороны по половине
	n0 = fs_n;
	for (uint8_t k = 0; k < n0; k++) {
		fs_t *f = &fs[k];
		uint8_t x = f->x, y = f->y, z = f->z;
		if (!f->smoke) continue;
		if (!f->fire) {
			f->smoke--;
			if (!f->smoke) continue;
			for (uint8_t d = 0; d <= 6; d += 2) {
				uint8_t nx, ny;
				if (blocked(x, y, z, d, &nx, &ny)) continue;
				fs_t *t = find(nx, ny, z);
				if (!t || !t->smoke || (!t->fire && (t->ov & 15))) add_smoke(nx, ny, z, fs[k].smoke);
			}
		} else {
			uint8_t half = f->smoke / 2;
			if (z + 1 < mapgen_sz()) {
				uint8_t c[4];
				cell(x, y, z + 1, c);
				if (!c[0]) add_smoke(x, y, z + 1, half);
			}
			for (uint8_t d = 0; d <= 6; d += 2) {
				uint8_t nx, ny;
				if (!blocked(x, y, z, d, &nx, &ny)) add_smoke(nx, ny, z, half);
			}
		}
	}
	// Tile::prepareNewTurn: наложившийся дым усредняется; огонь и дым бьют стоящего
	for (uint8_t k = 0; k < fs_n; k++) {
		fs_t *f = &fs[k];
		uint8_t ov = f->ov & 15;
		if (ov && f->smoke && !f->fire) f->smoke = clamp15((int16_t)(f->smoke / ov) - 1, 0, 15);
		f->ov &= 0xF0;
		if (!f->smoke) continue;
		uint8_t u = unit_at(f->x, f->y, f->z);
		if (u == 0xFF) continue;
		if (f->fire) {
			hurt(u, f->smoke, DT_IN, n);
			int16_t m = dmg_mod(far_word(UNITS_FAR + (uint16_t)u * sizeof(unit_t) + offsetof(unit_t, armor_rule)), DT_IN);
			if (m > 0 && rng_percent((uint8_t)(40 * m / 100 > 100 ? 100 : 40 * m / 100))) {
				uint8_t bt = (uint8_t)rng_range(0, (uint16_t)(5 * m / 100));
				if (uf[u] < bt) uf[u] = bt;
			}
		} else if (!bat_depth()) hurt(u, (uint8_t)(f->smoke / 4 + 1), DT_SMOKE, n);   // под водой дым не душит
	}
	// погасшие — из списка
	uint8_t w = 0;
	for (uint8_t k = 0; k < fs_n; k++)
		if (fs[k].fire || fs[k].smoke) fs[w++] = fs[k];
	fs_n = w;
	return 1;
}

// SPECAB_BURNFLOOR / BURN_AND_EXPLODE: юнит u поджигает клетку (x, y, z) силой power (UnitWalkBState.cpp:181-183
// — шаг, ignite(1); MeleeAttackBState.cpp:139-142 — клетка цели удара, ignite(15)); у прочих — ничего
void fs_burnfloor(uint8_t u, uint8_t x, uint8_t y, uint8_t z, uint8_t power) __banked
{
	rtab_t t;
	uint16_t ty = far_word(UNITS_FAR + (uint16_t)u * sizeof(unit_t) + offsetof(unit_t, type));
	if (!rtab_open(RES_RULE_UNITS, &t) || ty >= t.n) return;
	uint8_t sa = (uint8_t)rtab_word(&t, ty, offsetof(r_units_t, specab));
	if ((sa == 2 || sa == 3) && ignite(x, y, z, power)) {   // загорелось — виду сразу
		fl_rebuild(fs_page);
		bv_sync(nunits);
		bv_cell(x, y, z);
	}
}

uint8_t fs_firehit(uint16_t armor) __banked
{
	int16_t d = (int16_t)((int32_t)dmg_mod(armor, DT_IN) * rng_range(5, 10) / 100);
	return d <= 0 ? 0 : d > 255 ? 255 : (uint8_t)d;
}

uint8_t fs_burn(uint8_t u, uint16_t armor) __banked
{
	if (u >= MAX_BUNITS || !uf[u]) return 0;
	uf[u]--;
	int16_t m = dmg_mod(armor, DT_IN);
	int16_t d = (int16_t)((int32_t)m * rng_range(5, 10) / 100);
	return d <= 0 ? 0 : d > 255 ? 255 : (uint8_t)d;
}

// Кто горит — бит на юнита в d (MAX_BUNITS / 8 байт): вид рисует огонь поверх них (bview.c build_range)
void fs_ufb(uint8_t *d) __banked
{
	memset(d, 0, MAX_BUNITS / 8);
	for (uint8_t i = 0; i < MAX_BUNITS; i++) if (uf[i]) d[i >> 3] |= (uint8_t)(1 << (i & 7));
}

uint8_t fs_burning(uint8_t u) __banked
{
	return u < MAX_BUNITS ? uf[u] : 0;
}
