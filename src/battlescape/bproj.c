// Снаряды и мины боя (банк 16: в банках боя места нет): снаряд со взрывчаткой (ProjectileFlyBState::think
// REF/OpenXcom/src/Battlescape/ProjectileFlyBState.cpp:564-577 -> ExplosionBState с обоймой) и бесконтактная
// граната (BattlescapeGame::checkForProximityGrenades, BattlescapeGame.cpp:2134-2169). Сам площадной
// взрыв — bexpl.c (банк 39, ex_item).
#include <stdint.h>
#include <stddef.h>
#include "far.h"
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
	for (uint16_t i = 0; i < BI_MAX && nc < CAND_MAX; i++) {
		far_read(tb + i * sizeof b, &b, sizeof b);
		uint8_t bz = b.z;                    // сравнения — с копиями (SDCC 4.5)
		if (b.owner != BI_GROUND || b.rounds != 1 || bz != z) continue;
		// клетка юнита или соседняя: x в [v.x - 1, v.x + s]
		if ((uint8_t)(b.x - v.x + 1) > s + 1 || (uint8_t)(b.y - v.y + 1) > s + 1 || b.item >= t.n) continue;
		if ((uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, battle_type)) != BT_PROXIMITYGRENADE) continue;
		cand[nc++] = (uint8_t)i;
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
						far_fill(a, BI_NONE, 1);     // removeItem
						fl_rebuild(q->page);
						bv_sync(q->n);
						bv_cell(b.x, b.y, b.z);
						bv_walk_done();              // идущий — стойкой (шаг кончился)
						// точка — z · 24 + T_Level клетки (:2155; у гранат конца хода знак другой, :385)
						uint8_t c[4];
						far_read(q->cells + ((uint32_t)((uint16_t)b.z * q->sy + b.y) * q->sx + b.x) * 4, c, 4);
						int8_t tl = c[0] ? (int8_t)far_byte(FAR(q->page, PF_TLEVEL) + c[0]) : 0;
						if (c[3]) { int8_t o = (int8_t)far_byte(FAR(q->page, PF_TLEVEL) + c[3]); if (o < tl) tl = o; }
						int16_t p[3];
						p[0] = (int16_t)b.x * 16 + 8; p[1] = (int16_t)b.y * 16 + 8; p[2] = (int16_t)b.z * 24 + tl;
						ex_item(q, p, b.item, 0xFF); // getPreviousOwner — у нас не хранится
						return 1;
					}
	return 0;
}
