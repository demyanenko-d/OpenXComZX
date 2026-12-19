// Перевооружение корабля после боя кампании (банк 23: в банках боя места нет) — recoverItems и reequipCraft.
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
#include "bstage.h"
#include "text.h"
#include "screens.h"
// ---------------------------------------------------------------- перевооружение корабля
// Разбор кампании (recoverItems, DebriefingState.cpp:1642-1700; reequipCraft, :1552-1639). Вещи выживших — их раскладка
// (bdeb.c crew_after), упавшие в бою — bdeb.c loot; здесь — остальное лежащее на земле (куча груза корабля, брошенное
// бойцами): на поле за отрядом — всё, иначе — только в корабле. Уцелевшая техника — на склад с остатком снарядов обоймами
// (:1228-1243), погибшая — с груза. Затем груз корабля и техника набираются со склада базы заново (сначала предметы,
// потом машины: снаряды — ammoPerVehicle обойм на машину, полный боезапас); чего не хватило — груз меньше, а запись — в
// список недостачи (ReequipStat, окно CannotReequipState — bdeb.c). Обоймы с поля — патронами: по типу, на склад — целыми
// обоймами (всего / ёмкость, остаток пропадает, как у оригинала).
// Техника, которую не высадили, остаётся в грузе как была.
typedef struct { uint8_t it; uint16_t n; } rq_t;
static uint8_t __at(0xBF00) rq_n;            // недостача: записей (память банка 23)
static rq_t __at(0xBF01) rq[8];              //   предмет и сколько не хватило (до #BF18)
// Патроны обойм с поля по типу (recoverItems: _rounds) — на склад целыми обоймами: всего / ёмкость (:1470-1476)
typedef struct { uint8_t it; uint16_t r; } rr_t;
static uint8_t __at(0xBF19) rr_n;
static rr_t __at(0xBF1A) rr[12];            //   до #BF3E

static void rq_round(uint8_t it, uint8_t r)
{
	uint8_t k = 0, n = rr_n;
	for (; k < n; k++) if (rr[k].it == it) break;
	if (k == n) { if (n >= 12) return; rr[k].it = it; rr[k].r = 0; rr_n = n + 1; }
	rr[k].r += r;
}

static void rq_add(uint8_t it, uint16_t n)
{
	uint8_t k = rq_n;
	if (k >= 8 || !n) return;
	rq[k].it = it; rq[k].n = n;
	rq_n = k + 1;
}

// Счёт по слотам груза: предмет it — в dl слота, где он в грузе (ct — типы слотов), иначе мимо
static void rq_cnt(const uint8_t *ct, int8_t *dl, uint16_t it, int8_t v)
{
	for (uint8_t k = 0; k < CARGO_ITEMS; k++)
		if (ct[k] == it) { dl[k] += v; return; }
}

// На склад базы b предмет item (с флагом recover, как bdeb.c store)
static void rq_store(uint8_t b, const rtab_t *ti, uint16_t item, uint16_t n)
{
	if (item >= ti->n || item >= MAX_ITEMS) return;
	if (!(rtab_word(ti, item, offsetof(r_items_t, flags)) & ITEMS_F_RECOVER)) return;
	ST->base[b].items[item] += n;
}

// Снаряд техники it (первый compatibleAmmo, NONE8 — без снарядов) и обойм на машину (ammoPerVehicle)
static uint8_t rq_ammo(const rtab_t *ti, uint8_t it, uint16_t *per, int16_t *cs)
{
	rlist_t am;
	far_read(ti->base + 8 + (uint32_t)it * ti->size + offsetof(r_items_t, compatible_ammo), &am, sizeof am);
	int16_t tc = (int16_t)rtab_word(ti, it, offsetof(r_items_t, clip_size));
	*cs = tc; *per = 0;
	if (!am.n) return NONE8;
	uint16_t a;
	rtab_tail(ti, am.off, &a, 2);
	if (a >= ti->n || a >= MAX_ITEMS) return NONE8;
	int16_t ac = (int16_t)rtab_word(ti, a, offsetof(r_items_t, clip_size));
	if (tc > 0 && ac > 0) *per = (uint16_t)(tc / ac);
	else { *per = ac > 0 ? (uint16_t)ac : 1; *cs = ac; }
	return (uint8_t)a;
}

static uint8_t reequip(uint8_t page, uint8_t nsold, uint8_t craft, uint8_t field)
{
	rtab_t ti;
	uint8_t pg = page, ns = nsold, cr = craft, fl = field;   // параметры — после вызовов: копии (SDCC 4.5)
	rq_n = 0;
	rr_n = 0;
	if (cr >= MAX_CRAFTS || !rtab_open(RES_RULE_ITEMS, &ti)) return 0;
	uint8_t b = ST->craft[cr].base, cg = ST->craft[cr].cargo;
	if (b >= MAX_BASES || cg >= MAX_CARGO) return 0;
	uint8_t cx, cy, cw, cl, cb;
	mapgen_craft(&cx, &cy, &cw, &cl, &cb);
	for (uint16_t i = 0; i < BI_MAX; i++) {      // лежащее на земле — на склад
		bitem_t it;
		far_read(FAR(pg + 1, TL_BITEMS) + i * sizeof it, &it, sizeof it);
		if (it.owner != BI_GROUND || it.slot == BI_DROP || it.item >= ti.n) continue;
		if (!fl && ((uint8_t)(it.x - cx) >= cw || (uint8_t)(it.y - cy) >= cl)) continue;
		uint8_t bt = (uint8_t)rtab_word(&ti, it.item, offsetof(r_items_t, battle_type));
		if (bt == 11 || it.item == gv.alien_fuel) continue;   // труп, топливо
		if (bt == BT_AMMO) { rq_round((uint8_t)it.item, it.rounds); continue; }   // обойма — патронами
		rq_store(b, &ti, it.item, 1);
		if (it.ammo != 0xFFFF && it.rounds) rq_round((uint8_t)it.ammo, it.rounds);
	}
	// Бойцы (bi_save): у кого своя раскладка — вещи остаются за ними (раскладка — то, что в руках в конце боя), и что они
	// унесли из кучи сверх неё, грузу больше не нужно (dl — по слотам груза); снаряжённые из груза (autoEquip, раскладки
	// нет) — их вещи обратно на склад, как куча
	int8_t dl[CARGO_ITEMS];
	uint8_t ct[CARGO_ITEMS];
	for (uint8_t k = 0; k < CARGO_ITEMS; k++) { dl[k] = 0; ct[k] = ST->cargo[cg].it[k].item; }
	for (uint8_t i = 0; i < ns; i++) {
		unit_t u;
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		if (u.type != 0xFFFF || u.sol == 0xFF || (!u.alive && !u.hp)) continue;
		uint8_t lay = 0, us = u.sol;
		uint16_t ni = ST->ninv;
		for (uint16_t j = 0; j < ni; j++) {      // раскладка до боя (bi_save её ещё не переписал)
			inv_t v;
			inv_get(j, &v);
			if (v.soldier != us) continue;
			lay = 1;
			rq_cnt(ct, dl, v.item, -1);
			if (v.ammo != INV_NONE) rq_cnt(ct, dl, v.ammo, -1);
		}
		for (uint16_t j = 0; j < BI_MAX; j++) {
			bitem_t it;
			far_read(FAR(pg + 1, TL_BITEMS) + j * sizeof it, &it, sizeof it);
			if (it.owner != i || it.item >= ti.n) continue;
			if (lay) {
				rq_cnt(ct, dl, it.item, 1);
				if (it.ammo != 0xFFFF) rq_cnt(ct, dl, it.ammo, 1);
			} else {
				uint8_t bt = (uint8_t)rtab_word(&ti, it.item, offsetof(r_items_t, battle_type));
				if (bt == BT_AMMO) rq_round((uint8_t)it.item, it.rounds);
				else {
					rq_store(b, &ti, it.item, 1);
					if (it.ammo != 0xFFFF && it.rounds) rq_round((uint8_t)it.ammo, it.rounds);
				}
			}
		}
	}
	for (uint8_t k = 0; k < rr_n; k++) {       // патроны — целыми обоймами
		int16_t cs = (int16_t)rtab_word(&ti, rr[k].it, offsetof(r_items_t, clip_size));
		if (cs > 0) rq_store(b, &ti, rr[k].it, rr[k].r / (uint16_t)cs);
	}
	uint8_t done = 0;                            // машины, побывавшие в бою (биты слотов груза)
	for (uint8_t i = 0; i < ns; i++) {
		unit_t u;
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		if (u.type == 0xFFFF || u.dset >= CARGO_VEH) continue;
		uint8_t vt = ST->cargo[cg].veh[u.dset].type;
		if (vt == NONE8) continue;
		done |= (uint8_t)(1 << u.dset);
		if (!u.alive && !u.hp) { ST->cargo[cg].veh[u.dset].type = NONE8; continue; }   // погибла (bdeb.c — строка)
		ST->base[b].items[vt]++;                 // уцелела — на склад, снаряды обоймами
		bitem_t w;
		uint16_t per;
		int16_t cs;
		uint8_t a = rq_ammo(&ti, vt, &per, &cs);
		if (a != NONE8 && bi_hand(pg, i, 1, &w) && w.ammo != 0xFFFF && w.rounds) {
			int16_t ac = (int16_t)rtab_word(&ti, a, offsetof(r_items_t, clip_size));
			int16_t tc = (int16_t)rtab_word(&ti, vt, offsetof(r_items_t, clip_size));
			ST->base[b].items[a] += tc && ac > 0 ? (uint16_t)(w.rounds / ac) : w.rounds;
		}
	}
	for (uint8_t k = 0; k < CARGO_ITEMS; k++) {  // груз — со склада
		uint8_t it = ST->cargo[cg].it[k].item, q = ST->cargo[cg].it[k].qty;
		if (it == NONE8 || !q || it >= MAX_ITEMS) continue;
		int8_t d = dl[k];
		uint8_t nd = d <= 0 ? q : (uint8_t)d >= q ? 0 : q - (uint8_t)d;   // унесённое бойцами грузу не нужно
		uint16_t s = ST->base[b].items[it];
		uint8_t t = s < nd ? (uint8_t)s : nd;
		ST->base[b].items[it] = s - t;
		if (t < nd) rq_add(it, (uint16_t)(nd - t));
		ST->cargo[cg].it[k].qty = t;
		if (!t) ST->cargo[cg].it[k].item = NONE8;
	}
	for (uint8_t k = 0; k < CARGO_VEH; k++) {    // техника — со склада, снаряды — полный боезапас
		uint8_t vt = ST->cargo[cg].veh[k].type;
		if (vt == NONE8 || !(done & (uint8_t)(1 << k))) continue;
		uint16_t per;
		int16_t cs;
		uint8_t a = rq_ammo(&ti, vt, &per, &cs);
		if (!ST->base[b].items[vt]) { rq_add(vt, 1); ST->cargo[cg].veh[k].type = NONE8; continue; }
		if (a != NONE8) {
			uint16_t s = ST->base[b].items[a];
			if (s < per) { rq_add(a, per - s); ST->cargo[cg].veh[k].type = NONE8; continue; }   // машина остаётся на складе
			ST->base[b].items[a] = s - per;
		}
		ST->base[b].items[vt]--;
		ST->cargo[cg].veh[k].ammo = cs;
	}
	return rq_n;
}

uint8_t st_reequip(uint8_t page, uint8_t nsold, uint8_t craft, uint8_t field) __banked
{
	uint8_t old = pg_map3(STATE_PAGE);          // ST — в Win3 (дальние чтения возвращают её же)
	uint8_t n = reequip(page, nsold, craft, field);
	pg_map3(old);
	return n;
}

void st_rq_row(uint8_t row, uint8_t craft, char *buf) __banked
{
	rtab_t ti;
	uint8_t r = row, c = craft;                 // параметры — после вызовов: копии (SDCC 4.5)
	buf[0] = 0;
	if (r >= rq_n) return;
	if (rtab_open(RES_RULE_ITEMS, &ti) && rq[r].it < ti.n) str_copy(rtab_word(&ti, rq[r].it, 0), buf, 40);
	strcat(buf, "	");
	fmt_num(buf + strlen(buf), rq[r].n, 0);
	strcat(buf, "	");
	craft_name(c, buf + strlen(buf));
}
