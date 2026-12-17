// Огонь в ответ и общие помощники ИИ (банк 15; из bai.c — банк 36 переполнился): оружие в руке,
// досягаемость удара, выстрел, выбор между оружием и ударом, запись юнита для вида. Юниты — дальним
// доступом (units.h UNITS_FAR); память банка 36 (ai_hitby) — тоже дальним чтением.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "loader.h"
#include "units.h"
#include "bitems.h"
#include "bmenu.h"
#include "bview.h"
#include "vision.h"
#include "pathfind.h"
#include "doors.h"
#include "bact.h"
#include "bai.h"
#include "breact.h"
#include "sfx.h"
#include "../geoscape/base/scr_inv2.h"
#include "str_ids.h"

static const int8_t rdx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const int8_t rdy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
#define HITBY_FAR FAR(0xED, 0x3FA4)      // ai_hitby (bai.h) — память банка 36

static void u_get(uint8_t i, unit_t *u) { far_read(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u); }
static void u_set(uint8_t i, const unit_t *u) { far_write(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u); }

// Цена действия (getActionTUs): процент от времени юнита, flatRate — как есть
static uint8_t tu_cost(const unit_t *u, const r_items_t *w, uint8_t v)
{
	return (w->flags & ITEMS_F_FLAT_RATE) ? v : (uint8_t)((uint16_t)u->tu_max * v / 100);
}

// Запись юнита для вида (как ru_put экрана боя) и перерисовка его клетки
void ai_show(const aictx_t *c, uint8_t i, const unit_t *u) __banked
{
	runit_t r;
	r.x = u->x; r.y = u->y; r.z = u->z; r.dir = u->dir;
	r.flags = (u->alive && u->seen && (u->sheet || u->type == 0xFFFF) ? RU_ALIVE : 0)
		| (u->kneel ? RU_KNEEL : 0) | (u->size > 1 ? RU_BIG : 0);
	r.sheet = u->sheet;
	r.pad[0] = r.pad[1] = 0;
	far_write(FAR(c->page + 1, TL_RUNITS) + (uint16_t)i * sizeof r, &r, sizeof r);
	bv_sync(c->n);
}

// Годен ли предмет юниту a (TileEngine.cpp:1001-1021): боец X-COM — только изученный (requires,
// isResearched); на этой глубине (SavedBattleGame::isItemUsable, :2130-2153) — оружие или обойма
// только для воды — не на суше, только для суши — не под водой
static uint8_t usable(uint8_t a, const rtab_t *t, const bitem_t *b, const r_items_t *w)
{
	// боец кампании (sol != #FF: у отладочного боя исследований нет)
	if (far_byte(UNITS_FAR + (uint16_t)a * sizeof(unit_t) + offsetof(unit_t, sol)) != 0xFF &&
	    inv_item_str(b->item) == STR_ALIEN_ARTIFACT) return 0;
	uint16_t fl = w->flags;
	if (b->ammo < t->n) fl |= rtab_word(t, b->ammo, offsetof(r_items_t, flags));
	return !(fl & (bat_depth() ? ITEMS_F_LAND_ONLY : ITEMS_F_UNDERWATER_ONLY));
}

// Оружие в руке юнита a (getMainHandWeapon): огнестрельное с патронами — правой, иначе левой; негодное
// на этой глубине — нет оружия (AIModule.cpp:193, TileEngine.cpp:1021 — isItemUsable)
uint8_t ai_gun(const aictx_t *c, uint8_t a, bitem_t *b, uint8_t *right, r_items_t *w) __banked
{
	rtab_t t;
	if (!rtab_open(RES_RULE_ITEMS, &t)) return 0;
	for (uint8_t h = 1; h != 0xFF; h--) {
		if (!bi_hand(c->page, a, h, b) || b->item >= t.n) continue;
		rtab_get(&t, b->item, w);
		if (w->battle_type != 1) continue;            // BT_FIREARM
		if (w->compatible_ammo.n && (b->ammo == 0xFFFF || !b->rounds)) continue;
		*right = h;
		return usable(a, &t, b, w);
	}
	return 0;
}

// Выстрел юнита a действием act по клетке t (getFiringAccuracy: firing · точность оружия, с колена
// · 1.15, двуручное при занятой второй руке · 0.8): время, патроны, пули (bact.c)
void ai_fire(const aictx_t *c, uint8_t a, unit_t *u, const vu_t *t, uint8_t act, uint8_t cost,
	     uint8_t right, const bitem_t *b, const r_items_t *w) __banked
{
	bitem_t o;
	uint16_t acc = act == BA_AIMEDSHOT ? w->accuracy_aimed : act == BA_AUTOSHOT ? w->accuracy_auto : w->accuracy_snap;
	acc = (uint16_t)u->firing * acc / 100;
	if (u->kneel) acc = acc * 115 / 100;
	if (u->hp_max) acc = acc * (25 * u->hp / u->hp_max + 75) / 100;   // getAccuracyModifier: здоровье
	if ((w->flags & ITEMS_F_TWO_HANDED) && bi_hand(c->page, a, !right, &o)) acc = acc * 80 / 100;
	u->tu -= cost;
	u_set(a, u);
	bashot_t q;
	q.page = c->page; q.cells = c->cells; q.sx = c->sx; q.sy = c->sy; q.sz = c->sz;
	q.shooter = a; q.n = c->n; q.tx = t->x; q.ty = t->y; q.tz = t->z;
	q.action = act; q.acc = acc > 255 ? 255 : (uint8_t)acc; q.weapon = b->item; q.ammo = b->ammo;
	uint8_t shots = act == BA_AUTOSHOT ? w->auto_shots : 1;
	for (uint8_t k = 0; k < shots; k++) {
		if (w->compatible_ammo.n) {
			bitem_t r;
			if (!bi_hand(c->page, a, right, &r) || !r.rounds) break;
			bi_spend(c->page, a, right);
		}
		ba_shot(&q);
	}
}

// Оружие ближнего боя в руке (getMeleeWeapon): BT_MELEE с ценой удара
uint8_t ai_club(const aictx_t *c, uint8_t a, bitem_t *b, uint8_t *right, r_items_t *w) __banked
{
	rtab_t t;
	if (!rtab_open(RES_RULE_ITEMS, &t)) return 0;
	for (uint8_t h = 1; h != 0xFF; h--) {
		if (!bi_hand(c->page, a, h, b) || b->item >= t.n) continue;
		rtab_get(&t, b->item, w);
		if (w->battle_type == BT_MELEE && w->tu_melee) { *right = h; return usable(a, &t, b, w); }
	}
	return 0;
}

// Досягаемость удара (validMeleeRange, TileEngine.cpp:2875-2930): клетка юнита (у 2x2 — любая из
// четырёх) и шаг в направлении d попадают в клетки цели на том же этаже; в hit — эта клетка (x, y).
// Упрощено: без ступеней (этаж выше и ниже) и без линии через стену (canTargetUnit)
uint8_t ai_reach(const unit_t *u, uint8_t d, const unit_t *t, uint8_t *hit) __banked
{
	if (t->z != u->z || !t->alive) return 0;
	for (uint8_t q = 0; q < u->size * u->size; q++) {
		uint8_t x = (uint8_t)(u->x + (q & 1) + rdx[d]), y = (uint8_t)(u->y + (q >> 1) + rdy[d]);
		if ((uint8_t)(x - t->x) < t->size && (uint8_t)(y - t->y) < t->size) { hit[0] = x; hit[1] = y; return 1; }
	}
	return 0;
}

// И огнестрельное, и ближнего боя (selectMeleeOrRanged :2047-2104): раз на решение — шанс удара 10,
// + (урон − 50) / 2 при уроне больше 50 (мощность, + сила при strengthApplied, · модификатор брони
// цели), −20 за каждого видимого врага сверх одного; здоровый (от 2/3) — агрессия 0: −20, больше 1:
// +10 · агрессия. 1 — бить (ГСЧ тратится)
uint8_t ai_modds(const aictx_t *c, const unit_t *u, uint8_t a, uint8_t tg, uint8_t nv, uint8_t ag) __banked
{
	{
		bitem_t b;
		uint8_t right;
		r_items_t w;
		if (!ai_club(c, a, &b, &right, &w)) return 0;
		int16_t dmg = (int16_t)w.power + ((w.flags & ITEMS_F_STRENGTH_APPLIED) ? u->strength : 0), odds = 10;
		unit_t t;
		rtab_t ta;
		u_get(tg, &t);
		if (rtab_open(RES_RULE_ARMORS, &ta) && t.armor_rule < ta.n) {   // Armor::getDamageModifier
			r_armors_t ar;
			rtab_get(&ta, t.armor_rule, &ar);
			if (w.damage_type < ar.damage_modifier.n) {
				int16_t m;
				rtab_tail(&ta, ar.damage_modifier.off + w.damage_type * 2, &m, 2);
				dmg = (int16_t)((int32_t)dmg * m / 100);
			}
		}
		if (dmg > 50) odds += (dmg - 50) / 2;
		if (nv > 1) odds -= 20 * (int16_t)(nv - 1);
		if (odds > 0 && u->hp >= 2 * u->hp_max / 3) {
			if (!ag) odds -= 20;
			else if (ag > 1) odds += 10 * (int16_t)ag;
			return (int16_t)rng_range(0, 99) < odds;
		}
	}
	return 0;
}

// Огонь в ответ (TileEngine::checkReactionFire, TileEngine.cpp:828-1090): на действие юнита m
// отвечают юниты другой стороны ближе 20 клеток, которые его видят (сектор и линия взгляда):
// ударом, если в руке оружие ближнего боя, m — в досягаемости по направлению, куда юнит смотрит, и
// времени больше цены удара (determineReactionType :992-1003 — удар раньше выстрела), иначе выстрелом
// навскидку (snap, патроны, дальность, времени больше цены); первым — с наибольшими очками реакции
// (getReactionScore: reactions · TU / TU max), и только если они не меньше очков самого m
// (getReactor); после ответа выбор заново. Упрощено: оружие бойца не проверяется на исследование
uint8_t ai_react(const aictx_t *c, uint8_t m) __banked
{
	unit_t mv, r;
	vu_t v[MAX_BUNITS];
	uint8_t res = 0;
	for (uint8_t tries = 0; tries < 8; tries++) {
		u_get(m, &mv);
		if (!mv.alive || mv.faction == FACTION_NEUTRAL) break;
		vis_fill(v, c->n, 0);
		uint8_t player = mv.faction == FACTION_PLAYER, br = 0xFF, bright = 0, bcost = 0;
		uint8_t lo = player ? c->nsold : 0, hi = player ? c->n : c->nsold;
		int16_t ms = mv.tu_max ? (int16_t)((uint16_t)mv.reactions * mv.tu / mv.tu_max) : 0, bs = -1;
		bitem_t bb;
		r_items_t bw;
		uint8_t bh[2];
		for (uint8_t i = lo; i < hi; i++) {
			u_get(i, &r);
			if (!r.alive || r.stun >= r.hp || r.faction == mv.faction || r.faction == FACTION_NEUTRAL) continue;
			int16_t dx = (int16_t)r.x - mv.x, dy = (int16_t)r.y - mv.y, dz = (int16_t)r.z - mv.z;
			uint16_t d2 = (uint16_t)(dx * dx + dy * dy + dz * dz);
			if (d2 > 400) continue;                       // MAX_VIEW_DISTANCE_SQR
			bitem_t b;
			uint8_t right, cost = 0, h[2];
			r_items_t w;
			if (ai_club(c, i, &b, &right, &w) && ai_reach(&r, r.dir, &mv, h)) {   // BA_HIT
				cost = tu_cost(&r, &w, w.tu_melee);
				if (r.tu <= cost) cost = 0;
			}
			if (!cost) {                                  // BA_SNAPSHOT
				h[0] = 0xFF;
				if (!ai_gun(c, i, &b, &right, &w) || !w.tu_snap || d2 >= (uint16_t)w.max_range * w.max_range) continue;
				cost = tu_cost(&r, &w, w.tu_snap);
				if (!cost || r.tu <= cost) continue;
			}
			// видит ли i юнита m: в секторе, а если в i попали (gotHit) — и без сектора
			uint16_t hb = 0;
			far_read(HITBY_FAR + (uint16_t)i * 2, &hb, 2);
			uint8_t hit = i < c->nsold ? hb != 0 : m < 16 && (hb >> m) & 1;
			if (!vis_pair(v, c->n, i, m, !hit)) continue;
			int16_t sc = r.tu_max ? (int16_t)((uint16_t)r.reactions * r.tu / r.tu_max) : 0;
			if (sc > bs) { bs = sc; br = i; bright = right; bcost = cost; bb = b; bw = w; bh[0] = h[0]; bh[1] = h[1]; }
		}
		if (br == 0xFF || ms > bs) break;
		u_get(br, &r);
		if (r.faction == FACTION_PLAYER) ba_exp(br, EXP_REACT);   // getReactor: addReactionExp
		if (bh[0] != 0xFF) {                          // удар (MeleeAttackBState): уже лицом к m
			bafire_t q;
			q.s.page = c->page; q.s.cells = c->cells; q.s.sx = c->sx; q.s.sy = c->sy; q.s.sz = c->sz;
			q.s.shooter = br; q.s.n = c->n; q.s.tx = bh[0]; q.s.ty = bh[1]; q.s.tz = mv.z;
			q.s.action = BA_HIT; q.s.acc = 0;
			q.hand = bright; q.tu = bcost;
			if (ba_fire(&q)) break;
		} else {
			uint8_t d = dir_to((int16_t)mv.x - r.x, (int16_t)mv.y - r.y);
			if (r.h_kneel & U_TURRET) r.h_kneel = U_TURRET | ((d - r.dir) & 7);   // у техники — только башня (units.h)
			else r.dir = d;
			u_set(br, &r);
			ai_show(c, br, &r);
			if (r.seen || r.faction == FACTION_PLAYER) bv_cell(r.x, r.y, r.z);
			ai_fire(c, br, &r, &v[m], BA_SNAPSHOT, bcost, bright, &bb, &bw);
		}
		res = AI_SEE | AI_HIT;
	}
	return res;
}

