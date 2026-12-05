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
#include "bstage.h"
#include "str_ids.h"
#include "text.h"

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

// Развёртывание сбитого или севшего НЛО типа utype — по имени типа (BattlescapeGenerator::run);
// перенесено из bstage.c (банк 32 полон)
uint16_t st_ufo_deploy(uint8_t utype) __banked
{
	rtab_t t;
	if (!rtab_open(RES_RULE_UFOS, &t) || utype >= t.n) return 0xFFFF;
	uint16_t name = rtab_word(&t, utype, 0);
	if (!rtab_open(RES_RULE_ALIENDEPLOYMENTS, &t)) return 0xFFFF;
	uint16_t i;
	for (i = 0; i < t.n; i++) {
		uint16_t w = rtab_word(&t, i, 0);    // сравнение — с копией (SDCC 4.5, checkasm)
		if (w == name) break;
	}
	return i < t.n ? i : 0xFFFF;
}

// Брифинг обороны базы b (BriefingState.cpp:131-134): строки цели нет, вместо корабля — «Base> {0}»
void bb_brief(uint8_t slot, char *buf, uint8_t b) __banked
{
	if (slot == 2) str_fmt(buf, str_get(STR_BASE_UC_), ST->base[b].name, "");
}

// Перенесено из bitems.c (банк 33 полон)
extern uint8_t bi_dbg;                   // bitems.c: тип предмета отладочному бою
// Отладочное оружие: первое ручное огнестрельное без исследований, что продаётся, и его обойма

uint8_t bb_debug_gun(uint16_t *gun, uint16_t *clip, uint8_t *rounds) __banked
{
	rtab_t t;
	r_items_t it;
	uint8_t d = bi_dbg;
	if (!rtab_open(RES_RULE_ITEMS, &t)) return 0;
	for (uint16_t i = 0; i < t.n; i++) {
		rtab_get(&t, i, &it);
		if (d && d != BT_AMMO && d != 10) {
			// аптечка и пси-оружие пришельцев не продаются (costBuy нет) — их берём без этого условия
			if (it.battle_type != d || it.requires.n || (!it.cost_buy && d != BT_MEDIKIT && d != 9)) continue;
			*gun = i; *clip = 0xFFFF; *rounds = 0;
			return 1;
		}
		if (it.battle_type != BT_FIREARM || !it.compatible_ammo.n
		    || (it.flags & ITEMS_F_FIXED_WEAPON)) continue;   // не оружие танка
		if (d == 10 ? !it.waypoints : it.requires.n || !it.cost_buy) continue;   // ракетомёт — и с исследованием
		uint16_t a;
		uint8_t k = 0;
		do rtab_tail(&t, it.compatible_ammo.off + k * 2, &a, 2);   // 2: обойма DT_HE (Heavy Cannon HE, GC-HE)
		while (d == BT_AMMO && (uint8_t)rtab_word(&t, a, offsetof(r_items_t, damage_type)) != 3 && ++k < it.compatible_ammo.n);
		if (k == it.compatible_ammo.n) continue;
		*gun = i; *clip = a;
		rtab_get(&t, a, &it);
		*rounds = it.clip_size > 0 ? (uint8_t)it.clip_size : 0;
		return 1;
	}
	return 0;
}

