// Бой обороны базы X-COM (банк 14, 26_next_plans_2 §5): то, что у оригинала завязано на базу, а не
// на корабль. Карта базы — mapgen.c (base_map), отряд — units.c и deploy.c (узлы NR_XCOM), разбор —
// bdeb.c; здесь — снаряжение со склада. Статических переменных нет: Win1 полон.
#include <stdint.h>
#include <stddef.h>
#include "far.h"
#include "pages.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "state.h"
#include "bitems.h"
#include "bbase.h"

#define BT_CORPSE 11

// Добавить n штук предмета it в список (одинаковые — одной строкой, количество до 255)
static uint8_t add(uint8_t *ci, uint8_t *cq, uint8_t nc, uint8_t max, uint8_t it, uint16_t n)
{
	uint8_t k;
	for (k = 0; k < nc; k++) if (ci[k] == it) break;
	if (k == nc) {
		if (nc >= max) return nc;
		ci[k] = it; cq[k] = 0; nc++;
	}
	uint16_t s = cq[k] + n;
	cq[k] = s > 255 ? 255 : (uint8_t)s;
	return nc;
}

// BattlescapeGenerator::deployXCOM (:733-772), база без корабля: склад базы — только то, что имеет
// смысл в бою (canBeEquippedBeforeBaseDefense, есть bigSprite, battleType не NONE и не CORPSE, не
// встроенное, исследовано), и груз кораблей на базе (не в полёте). Оригинал снимает вещи со склада и
// возвращает подобранное в разборе; у нас — копия, склад не трогается (26 §5, Э3)
uint8_t bb_stock(uint8_t b, uint8_t *ci, uint8_t *cq, uint8_t max) __banked
{
	rtab_t t;
	uint8_t nc = 0;
	if (b >= MAX_BASES || !rtab_open(RES_RULE_ITEMS, &t)) return 0;
	uint8_t old = pg_map3(STATE_PAGE);
	for (uint8_t i = 0; i < MAX_ITEMS && i < t.n; i++) {
		uint16_t n = ST->base[b].items[i];
		if (!n) continue;
		r_items_t it;
		rtab_get(&t, i, &it);
		uint8_t bt = it.battle_type;
		if ((it.flags & (ITEMS_F_IGNORE_IN_BASE_DEFENSE | ITEMS_F_FIXED_WEAPON)) || it.big_sprite < 0
		    || bt == BT_NONE || bt == BT_CORPSE || !res_list_done(RES_RULE_ITEMS, i, offsetof(r_items_t, requires))) continue;
		nc = add(ci, cq, nc, max, i, n);
	}
	for (uint8_t c = 0; c < MAX_CRAFTS; c++) {
		craft_t *cr = &ST->craft[c];
		if (cr->type == NONE8 || cr->base != b || cr->status == CS_OUT || cr->transit) continue;
		uint8_t cg = cr->cargo;
		if (cg >= MAX_CARGO) continue;
		for (uint8_t k = 0; k < CARGO_ITEMS; k++) {
			uint8_t it = ST->cargo[cg].it[k].item, n = ST->cargo[cg].it[k].qty;
			if (it != NONE8 && n) nc = add(ci, cq, nc, max, it, n);
		}
	}
	pg_map3(old);
	return nc;
}
