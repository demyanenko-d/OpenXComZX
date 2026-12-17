// Техника X-COM в бою (BattlescapeGenerator::addXCOMVehicle, BattlescapeGenerator.cpp:885-924; банк 14): машины из груза
// корабля (cargo_t veh: предмет и боезапас) — юнитами отряда после солдат. Юнит — по правилу units с тем же id, что
// у предмета (items unit, конвертер), без поправки сложности; лист брони — как у пришельцев (deploy.c aliens_sheet);
// клетка — свободные 2x2 в корабле (иначе рядом с серединой поля). Встроенное оружие — сам предмет техники в правой
// руке, снаряд — первый из compatibleAmmo с боезапасом машины (Vehicle::getAmmo). Номер машины в грузе — в unit_t.dset
// (у пришельцев там запись развёртывания) — разбор вернёт по нему боезапас и снимет погибшую.
// Башня — кадры 32.. листа машины (items turretSheet), поворот — U_TURRET в unit_t.h_kneel (units.h). Путь — квадратом 2x2 (pathfind.c big_at).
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
#include "units.h"
#include "bitems.h"
#include "bequip.h"
#include "deploy.h"
#include "bhwp.h"

// Клетка под машину: пол есть, объекта нет (как units.c cell_free), на этаже 0
static uint8_t free_cell(const bload_t *q, uint8_t x, uint8_t y)
{
	uint8_t c[4];
	if (x >= q->sx || y >= q->sy) return 0;
	far_read(q->cells + ((uint32_t)y * q->sx + x) * 4, c, 4);
	return c[0] && !c[3];
}

// Четыре клетки (x..x+1, y..y+1) свободны и не заняты юнитами 0..n-1
static uint8_t free_2x2(const bload_t *q, uint8_t n, uint8_t x, uint8_t y)
{
	for (uint8_t k = 0; k < 4; k++)
		if (!free_cell(q, (uint8_t)(x + (k & 1)), (uint8_t)(y + (k >> 1)))) return 0;
	for (uint8_t i = 0; i < n; i++) {
		unit_t o;
		far_read(FAR(q->page + 1, TL_UNITS) + (uint16_t)i * sizeof o, &o, sizeof o);
		uint8_t s = o.size > 1 ? 1 : 0;
		if (o.z == 0 && (uint8_t)(o.x - x + s) <= 1 + s && (uint8_t)(o.y - y + s) <= 1 + s) return 0;
	}
	return 1;
}

uint8_t hwp_deploy(const bload_t *q, uint8_t n) __banked
{
	if (q->crew >= MAX_CRAFTS) return n;         // отладочный бой и оборона базы — без техники
	uint8_t old = pg_map3(STATE_PAGE);
	uint8_t cg = ST->craft[(uint8_t)q->crew].cargo, vt[CARGO_VEH];
	for (uint8_t k = 0; k < CARGO_VEH; k++) vt[k] = cg < MAX_CARGO ? ST->cargo[cg].veh[k].type : NONE8;
	pg_map3(old);
	rtab_t ti;
	if (!rtab_open(RES_RULE_ITEMS, &ti)) return n;
	for (uint8_t k = 0; k < CARGO_VEH && n < MAX_UNITS; k++) {
		if (vt[k] == NONE8 || vt[k] >= ti.n) continue;
		uint16_t type = rtab_word(&ti, vt[k], offsetof(r_items_t, unit));
		if (type == 0xFFFF) continue;
		unit_t u;
		memset(&u, 0, sizeof u);
		uint16_t res = units_make(&u, type);
		uint16_t ts = rtab_word(&ti, vt[k], offsetof(r_items_t, turret_sheet));
		if (ts) res = ts;                            // лист с башней этой машины (конвертер: ASHEET_..._K<turretType>)
		u.faction = FACTION_PLAYER; u.seen = 1; u.sol = 0xFF; u.node = 0xFFFF; u.dset = k;
		if (ts) u.h_kneel = U_TURRET;               // башня смотрит туда же, куда корпус (setDirection)
		u.sheet = aliens_sheet(q->page, res, u.armor_rule, u.size);
		// клетка: в корабле подряд по рядам, иначе — от середины поля
		uint8_t ok = 0;
		uint8_t y0 = q->cw ? q->cy : (uint8_t)(q->sy / 2), y1 = q->cw ? (uint8_t)(q->cy + q->cl) : q->sy;
		uint8_t x0 = q->cw ? q->cx : 0, x1 = q->cw ? (uint8_t)(q->cx + q->cw) : q->sx;
		for (uint8_t pass = 0; pass < 2 && !ok; pass++) {
			if (pass) { y0 = (uint8_t)(q->sy / 2); y1 = q->sy; x0 = 0; x1 = q->sx; }
			for (uint8_t y = y0; y + 1 < y1 && !ok; y++)
				for (uint8_t x = x0; x + 1 < x1 && !ok; x++)
					if (free_2x2(q, n, x, y)) { u.x = x; u.y = y; ok = 1; }
		}
		if (!ok) continue;
		far_write(FAR(q->page + 1, TL_UNITS) + (uint16_t)n * sizeof u, &u, sizeof u);
		n++;
	}
	return n;
}

extern uint16_t mis_crew;                // scr_battle.c: корабль отряда

void hwp_items(uint8_t page, uint8_t i) __banked
{
	unit_t u;
	far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
	uint16_t c = mis_crew;
	if (u.dset >= CARGO_VEH || c >= MAX_CRAFTS) return;
	uint8_t old = pg_map3(STATE_PAGE);
	uint8_t cg = ST->craft[(uint8_t)c].cargo, it = NONE8;
	int16_t ammo = 0;
	if (cg < MAX_CARGO) { it = ST->cargo[cg].veh[u.dset].type; ammo = ST->cargo[cg].veh[u.dset].ammo; }
	pg_map3(old);
	rtab_t ti;
	r_items_t w;
	if (it == NONE8 || !rtab_open(RES_RULE_ITEMS, &ti) || it >= ti.n) return;
	rtab_get(&ti, it, &w);
	uint8_t nb = bi_count(), n = be_give(page, nb, i, it);   // встроенное оружие — в правую руку
	if (n > nb && w.compatible_ammo.n) {           // снаряд (addXCOMVehicle: compatibleAmmo.front) с боезапасом машины
		uint16_t am;
		rtab_tail(&ti, w.compatible_ammo.off, &am, 2);
		n = be_give(page, n, i, am);
		bitem_t b;
		far_t ba = FAR(page + 1, TL_BITEMS) + (uint16_t)nb * sizeof b;
		far_read(ba, &b, sizeof b);
		if (b.ammo != 0xFFFF) { b.rounds = ammo < 0 ? 0 : ammo > 255 ? 255 : (uint8_t)ammo; far_write(ba, &b, sizeof b); }
	}
	bi_used(n);
}

// Разбор (DebriefingState :1194-1197, :1225-1260; reequipCraft): погибшая машина — с груза корабля (строка STR_TANKS_DESTROYED
// считает bdeb.c), у уцелевшей — остаток боезапаса снаряда в правой руке. Оригинал возвращает машину и снаряды на склад и
// заново грузит корабль со склада (боезапас доливается) — у нас машина остаётся в грузе с тем, что осталось
void hwp_after(uint8_t page, uint8_t nsold, uint8_t craft) __banked
{
	for (uint8_t i = 0; i < nsold; i++) {
		unit_t u;
		bitem_t b;
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		if (u.type == 0xFFFF || u.dset >= CARGO_VEH) continue;
		uint8_t dead = !u.alive && !u.hp, has = bi_hand(page, i, 1, &b) && b.ammo != 0xFFFF;
		uint8_t old = pg_map3(STATE_PAGE);
		uint8_t cg = craft < MAX_CRAFTS ? ST->craft[craft].cargo : NONE8;
		if (cg < MAX_CARGO) {
			if (dead) ST->cargo[cg].veh[u.dset].type = NONE8;
			else if (has) ST->cargo[cg].veh[u.dset].ammo = b.rounds;
		}
		pg_map3(old);
	}
}
