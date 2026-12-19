// Части НЛО на карте для разбора (банк 40): st_specials и st_recovery (bstage.h), вынесены из
// банка 32 — он полон.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "pages.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "state.h"
#include "loader.h"
#include "bitems.h"
#include "game.h"
#include "mapgen.h"
#include "units.h"
#include "vision.h"
#include "bstage.h"

// Юниты для обзора (vu_t) из units[] экрана боя; seen — ставить VU_SEEN замеченным (вынесено из
// see_update банка 31; им же — bai.c fill_vu). Разбор записей — vision_s.s vu_fill (страница юнитов —
// в Win3): дальнее чтение записи целиком или разбор на C через указатель стоили ~600 тактов на юнита
typedef struct { vu_t *v; uint8_t n, seen; } vf_t;
static vf_t __at(0xBF04) VF;
void vu_fill(void);

void vis_fill(vu_t *v, uint8_t n, uint8_t seen) __banked
{
	_Static_assert(sizeof(unit_t) == 48 && offsetof(unit_t, faction) == 12 && offsetof(unit_t, size) == 14
		&& offsetof(unit_t, seen) == 34 && offsetof(unit_t, h_stand) == 41 && offsetof(unit_t, h_float) == 47, "vu_fill");
	VF.v = v; VF.n = n; VF.seen = seen;
	uint8_t old = pg_map3((uint8_t)(UNITS_FAR >> 14));
	vu_fill();
	pg_map3(old);
}

// targetType части пола/стены/объекта (loader.h TV_PROPS, байт 10)
static uint8_t special(uint8_t page, uint8_t part)
{
	return part ? far_byte(FAR(page + 2, TV_PROPS) + (uint16_t)part * TV_PSIZE + 10) : 0;
}

void st_specials(uint8_t page, uint16_t *cnt) __banked
{
	uint8_t sp[256];                         // targetType каждой части миссии
	for (uint16_t p = 0; p < 256; p++) sp[p] = special(page, (uint8_t)p);
	memset(cnt, 0, 16 * 2);
	far_t c = mapgen_cells();
	uint16_t n = (uint16_t)mapgen_sx() * mapgen_sy() * mapgen_sz();
	uint8_t buf[128];                        // клетки — по 32 за чтение, 4 части в каждой
	while (n) {
		uint8_t k = n > 32 ? 32 : (uint8_t)n;
		far_read(c, buf, (uint16_t)k * 4);
		for (uint16_t j = 0; j < (uint16_t)k * 4; j++) {
			uint8_t t = sp[buf[j]];
			if (t > 1 && t < 16) cnt[t]++;
		}
		c += (uint16_t)k * 4;
		n -= k;
	}
}

// Части НЛО на карте (DebriefingState.cpp:788-799, 1378-1392, 1446-1463): предметы со specialType > 1
// — строкой каждый, в порядке правил; клетка — recoveryPoints; сплавы (ALIEN_ALLOYS, 10) — /10 у
// НЛО, иначе /150; на склад базы корабля craft. Части цели миссии (nonRecoverType = objectiveType
// развёртывания, :1372-1384) — не трофей
uint8_t st_recovery(uint8_t page, uint8_t ufo, uint16_t craft, strow_t *out, uint8_t max, uint8_t skip) __banked
{
	uint16_t cnt[16];
	rtab_t ti;
	uint8_t sk = skip;                      // копия (SDCC 4.5: параметр-байт после вызовов)
	st_specials(page, cnt);
	if (!rtab_open(RES_RULE_ITEMS, &ti)) return 0;
	uint8_t k = 0, b = NONE8;
	if (craft < MAX_CRAFTS && ST->craft[(uint8_t)craft].type != NONE8) b = ST->craft[(uint8_t)craft].base;
	else if ((craft & 0xFF00) == 0x8000) b = (uint8_t)craft;   // оборона базы — на её склад
	for (uint16_t i = 0; i < ti.n && k < max; i++) {
		uint8_t sp = (uint8_t)rtab_word(&ti, i, offsetof(r_items_t, special_type));
		if (sp < 2 || sp > 15 || !cnt[sp] || sp == sk) continue;
		uint16_t n = cnt[sp], div = sp == 10 ? (ufo ? 10 : 150) : 1;
		int16_t v = (int16_t)((int32_t)n * (int16_t)rtab_word(&ti, i, offsetof(r_items_t, recovery_points)) / div);
		n /= div;
		if (!n) continue;
		out[k].str = rtab_word(&ti, i, 0); out[k].qty = n > 255 ? 255 : (uint8_t)n; out[k].score = v;
		k++;
		if (b < MAX_BASES && i < MAX_ITEMS) ST->base[b].items[i] += n;
	}
	// топливо пришельцев с поля (recoverItems :1652-1656; клетки источников — bexpl.c fuel_sources): строка alienFuel
	// после частей НЛО (:852) — по alienFuelQuantity за предмет и его recoveryPoints, столько же на склад
	uint16_t fi = gv.alien_fuel, nf = 0;
	if (fi == 0xFFFF || fi >= ti.n || k >= max) return k;
	for (uint16_t i = 0; i < BI_MAX; i++) {
		bitem_t bi;
		far_read(FAR(page + 1, TL_BITEMS) + i * sizeof bi, &bi, sizeof bi);
		if (bi.owner == BI_GROUND && bi.slot == BI_DROP && bi.item == fi) nf++;
	}
	if (!nf) return k;
	uint16_t n = nf * gv.alien_fuel_amount;
	out[k].str = rtab_word(&ti, fi, 0); out[k].qty = n > 255 ? 255 : (uint8_t)n;
	out[k].score = (int16_t)(nf * (int16_t)rtab_word(&ti, fi, offsetof(r_items_t, recovery_points)));
	if (b < MAX_BASES && fi < MAX_ITEMS && (rtab_word(&ti, fi, offsetof(r_items_t, flags)) & ITEMS_F_RECOVER)) ST->base[b].items[fi] += n;
	return (uint8_t)(k + 1);
}

// BattlescapeGenerator::setupObjectives (BattlescapeGenerator.cpp:2995-3008): части пола, стен и
// объекта с targetType == type по всей карте; первая клетка (x, y, z) — в at (сценарии)
uint16_t st_objcount(uint8_t page, uint8_t type, uint8_t *at) __banked
{
	uint8_t m[32], buf[128];
	uint8_t ty = type;                       // копия (SDCC 4.5: параметр-байт после вызовов)
	memset(m, 0, sizeof m);                  // части миссии с этим targetType
	for (uint16_t p = 1; p < 256; p++)
		if (special(page, (uint8_t)p) == ty) m[p >> 3] |= (uint8_t)(1 << (p & 7));
	far_t c = mapgen_cells();
	uint8_t sx = (uint8_t)mapgen_sx(), sy = (uint8_t)mapgen_sy();
	uint16_t n = 0, i = 0, all = (uint16_t)sx * sy * mapgen_sz();
	while (i < all) {                        // клетки — по 32 за чтение, 4 части в каждой
		uint8_t k = all - i > 32 ? 32 : (uint8_t)(all - i);
		far_read(c, buf, (uint16_t)k * 4);
		for (uint8_t j = 0; j < (uint8_t)(k * 4); j++) {
			uint8_t p = buf[j];
			if (!(m[p >> 3] & (uint8_t)(1 << (p & 7)))) continue;
			if (!n) {
				uint16_t cc = i + (j >> 2);
				at[0] = (uint8_t)(cc % sx);
				at[1] = (uint8_t)(cc / sx % sy);
				at[2] = (uint8_t)(cc / ((uint16_t)sx * sy));
			}
			n++;
		}
		c += (uint16_t)k * 4;
		i += k;
	}
	return n;
}

// Живые пленные (DebriefingState::recoverAlien :1731-1776): оглушённый пришелец — в камеру базы предметом с тем же id
// (units liveItem), если там есть место (Base::getAvailableContainment, до первого месяца — всегда); очки — value · 2,
// если тема с тем же id не изучена, иначе 10. Мест нет — его труп (строка трупов, склад — bdeb.c loot). Окна
// NoContainmentState («пришелец умер — нет камер») пока нет
static uint8_t __at(0xBBE0) lv_room;         // мест в камерах осталось
static uint8_t __at(0xBBE1) lv_mask[5];      // взятые в камеру юниты — бит на юнита (MAX_BUNITS)
static uint8_t __at(0xBBE6) lv_none;         // пленный, а камер нет (_noContainment) — окно над разбором

void st_live_reset(uint16_t craft) __banked
{
	uint8_t b = NONE8;
	if (craft < MAX_CRAFTS && ST->craft[(uint8_t)craft].type != NONE8) b = ST->craft[(uint8_t)craft].base;
	else if ((craft & 0xFF00) == 0x8000) b = (uint8_t)craft;
	memset(lv_mask, 0, sizeof lv_mask);
	lv_room = 0;
	lv_none = 0;
	if (ST->months < 0) { lv_room = 255; return; }
	if (b >= MAX_BASES) return;
	caps_t a, u;
	base_caps(b, &a, &u);
	if (a.aliens > u.aliens) lv_room = a.aliens - u.aliens > 255 ? 255 : (uint8_t)(a.aliens - u.aliens);
}

uint8_t st_live(uint8_t i, uint16_t type, int16_t *v) __banked
{
	rtab_t t;
	uint8_t k = i;                          // копия (SDCC 4.5: параметр-байт после вызовов)
	if (!lv_room) { lv_none = 1; return 0; }   // getAvailableContainment() == 0: труп, окно (DebriefingState.cpp:1746-1748)
	if (k >= MAX_BUNITS || !rtab_open(RES_RULE_UNITS, &t) || type >= t.n) return 0;
	if (rtab_word(&t, type, offsetof(r_units_t, live_item)) == 0xFFFF) return 0;
	uint16_t r = rtab_word(&t, type, offsetof(r_units_t, live_research));
	*v = r != 0xFFFF && !res_done(r) ? (int16_t)rtab_word(&t, type, offsetof(r_units_t, value)) * 2 : 10;
	lv_room--;
	lv_mask[k >> 3] |= (uint8_t)(1 << (k & 7));
	return 1;
}

// Был пленный без места в камерах — 1 (и забыть: окно — раз)
uint8_t st_live_none(void) __banked
{
	uint8_t r = lv_none;
	lv_none = 0;
	return r;
}

uint16_t st_live_item(uint8_t i, uint16_t type) __banked
{
	rtab_t t;
	uint8_t k = i;
	if (k >= MAX_BUNITS || !(lv_mask[k >> 3] & (uint8_t)(1 << (k & 7))) || !rtab_open(RES_RULE_UNITS, &t) || type >= t.n) return 0xFFFF;
	return rtab_word(&t, type, offsetof(r_units_t, live_item));
}

// SavedGame::getSoldierScore (:1667-1675)
static uint16_t s_score(const soldier_t *s)
{
	const rstats_t *c = &s->cur;
	uint16_t v = 2 * c->health + 2 * c->stamina + 4 * c->reactions + 4 * c->bravery
		+ 3 * (c->tu + 2 * c->firing) + c->melee + c->throwing + c->strength;
	if (c->psi_skill) v += c->psi_strength + 2 * c->psi_skill;
	return v + 10 * (s->missions + s->kills);
}

// Лучший по очкам солдат звания rank (inspectSoldiers); #FF — нет
static uint8_t s_best(uint8_t rank)
{
	uint16_t hi = 0;
	uint8_t k = 0xFF;
	for (uint8_t i = 0; i < ST->nsoldiers; i++) {
		soldier_t s;
		far_read(FAR(SOLDIER_PAGE, 0) + (uint16_t)i * sizeof s, &s, sizeof s);
		if (s.base == NONE8 || s.rank != rank) continue;
		uint16_t sc = s_score(&s);
		if (sc > hi) { hi = sc; k = i; }
	}
	return k;
}

static void s_promote(uint8_t i)
{
	soldier_t s;
	far_t a = FAR(SOLDIER_PAGE, 0) + (uint16_t)i * sizeof s;
	far_read(a, &s, sizeof s);
	s.rank++;                                    // promoteRank: _recentlyPromoted
	s.flags |= SF_PROMOTED;
	far_write(a, &s, sizeof s);
}

// Повышения званий по всему составу (SavedGame::handlePromotions :1510-1608): коммандер — один,
// если солдат не меньше 30; полковников — 1 на 23, капитанов — 1 на 11, сержантов — 1 на 5;
// каждое — лучшему по очкам званием ниже (fieldPromotions выключен — любой, не только с миссии)
void st_promotions(void) __banked
{
	uint8_t n = 0, cnt[6];
	memset(cnt, 0, sizeof cnt);
	for (uint8_t i = 0; i < ST->nsoldiers; i++) {
		soldier_t s;
		far_read(FAR(SOLDIER_PAGE, 0) + (uint16_t)i * sizeof s, &s, sizeof s);
		if (s.base == NONE8) continue;
		n++;
		if (s.rank < 6) cnt[s.rank]++;
	}
	uint8_t k;
	if (!cnt[5] && n >= 30 && (k = s_best(4)) != 0xFF) { s_promote(k); cnt[5]++; cnt[4]--; }
	while (n / 23 > cnt[4] && (k = s_best(3)) != 0xFF) { s_promote(k); cnt[4]++; cnt[3]--; }
	while (n / 11 > cnt[3] && (k = s_best(2)) != 0xFF) { s_promote(k); cnt[3]++; cnt[2]--; }
	while (n / 5 > cnt[2] && (k = s_best(1)) != 0xFF) { s_promote(k); cnt[2]++; }
}


