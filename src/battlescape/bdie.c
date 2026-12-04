// Гибель и оглушение юнита (банк 16; банк действий 36 полон): UnitDieBState
// (REF/OpenXcom/src/Battlescape/UnitDieBState.cpp) — пируэт до направления 3, падение кадрами
// die листа, затем вещи и тело на пол (convertUnitToCorpse, bfx.c fl_corpse).
//
// Такты (UnitDieBState.cpp:88-94, 145-176; BattlescapeState::DEFAULT_ANIM_SPEED = 100 мс):
//   - не смотрит на направление 3 — по шагу по часовой на такт в 33 мс (lookAt(dir + 1), turn());
//     дошёл до 3 — такт снова 100 мс;
//   - startFalling — фаза 0, затем keepFalling — фаза на такт (BattleUnit.cpp:1261-1286), пока
//     фаза не дойдёт до deathFrames брони (у всех 3, у зомби UFO 18 — у нас не больше ASH_DIE);
//   - в такте, где фаза дошла, юнит выбыл: тело на пол; ещё два такта (_extraFrame 1, 2) — и
//     состояние снято.
// Взрыв (DT_HE) пируэта и падения не показывает: направление сразу 3 («Proclamation from Lord
// Xenu», :56-73), тело на пол тут же. Направление 3 остаётся юниту и после — очнувшийся встаёт так.
// Кадр падения рисует вид: падающий — юнит «с собранным листом» ASH_VFALL, кадр — в записи TL_ADIE
// (loader.h); у бойца X-COM кадры 264.. его листа (TL_XDIE), у пришельца — ASH_FALL.. листа брони.
// У крупных (2x2) кадров падения в оригинале нет: пока падает, он нарисован как стоит.
#include <stdint.h>
#include <stddef.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "music.h"
#include "loader.h"
#include "units.h"
#include "bview.h"
#include "bfx.h"
#include "bact.h"
#include "bitems.h"

extern volatile uint16_t frames;         // crt0.s: кадры по 20 мс
extern uint8_t hid_on;                   // scr_battle.c: вместо карты — «Hidden Movement»

#define DT_HE 3

// Ждать, пока от кадра f0 пройдёт ms миллисекунд (такты от одного начала: перерисовка, ушедшая за
// кадр, не копится в задержке)
static void wait_until(uint16_t f0, uint16_t ms)
{
	while ((uint16_t)(frames - f0) * 20 < ms) {
		mus_fill();
		__asm__("halt");
	}
}

// Запись юнита для вида (рисуется, хоть alive уже 0) и перерисовка его клеток. fall — фаза
// падения + 1 (0 — ещё стоит: пируэт)
static void show(uint8_t page, uint8_t i, uint8_t n, const unit_t *u, uint8_t fall)
{
	runit_t r;
	far_t t = FAR(page + 1, 0);
	r.x = u->x; r.y = u->y; r.z = u->z; r.dir = u->dir;
	r.flags = RU_ALIVE | (u->kneel && !fall ? RU_KNEEL : 0) | (u->size > 1 ? RU_BIG : 0);
	r.sheet = u->sheet;
	r.pad[0] = r.pad[1] = 0;
	if (fall && u->size == 1) {              // кадр die + фаза — в запись падающего
		uint16_t src = u->sheet ? TL_ASH + ((uint16_t)(u->sheet - 1) * ASH_N + ASH_FALL + fall - 1) * TE_SIZE
			: TL_XDIE + (uint16_t)(fall - 1) * TE_SIZE;
		far_copy(t + TL_ADIE, t + src, TE_SIZE);
		r.sheet = ASH_VFALL; r.dir = 0;
	}
	far_write(t + TL_RUNITS + (uint16_t)i * sizeof r, &r, sizeof r);
	bv_sync(n);
	for (uint8_t k = 0; k < u->size * u->size; k++)
		bv_cell((uint8_t)(u->x + (k & 1)), (uint8_t)(u->y + (k >> 1)), u->z);
}

void ba_kill(uint8_t page, uint8_t i, uint8_t n, uint8_t type) __banked
{
	unit_t v;
	far_t a = UNITS_FAR + (uint16_t)i * sizeof v;
	far_read(a, &v, sizeof v);
	uint8_t vis = v.seen && (v.sheet || v.type == 0xFFFF);
	uint16_t f0 = frames, ms = 0;
	// Падает боец X-COM — карту видно и в «Hidden Movement» (Map::setUnitDying, Map.cpp:221;
	// UnitDieBState.cpp:86-89): окно сообщения в основном холсте цело, вернуть его — тем же сплитом
	uint8_t reveal = 0;
	if (type != DT_HE && hid_on && vis && v.faction == FACTION_PLAYER) { reveal = 1; bv_message(0); }
	if (type != DT_HE) {
		rtab_t t;
		uint8_t df = 3;                      // Armor::_deathFrames по умолчанию
		if (rtab_open(RES_RULE_ARMORS, &t) && v.armor_rule < t.n)
			df = (uint8_t)rtab_word(&t, v.armor_rule, offsetof(r_armors_t, death_frames));
		if (!df) df = 1;
		if (df > ASH_DIE) df = ASH_DIE;
		while (v.dir != 3) {                 // пируэт: DEFAULT_ANIM_SPEED / 3
			ms += 33;
			wait_until(f0, ms);
			v.dir = (v.dir + 1) & 7;
			if (vis) show(page, i, n, &v, 0);
		}
		for (uint8_t p = 1; p <= df; p++) {  // startFalling, keepFalling: фаза на такт
			ms += 100;
			wait_until(f0, ms);
			if (vis) show(page, i, n, &v, p);
		}
		ms += 100;                           // фаза дошла до deathFrames: выбыл
		wait_until(f0, ms);
	}
	v.dir = 3;
	far_write(a + offsetof(unit_t, dir), &v.dir, 1);
	{                                        // со сцены (не рисуется: alive уже 0)
		runit_t r;
		r.x = v.x; r.y = v.y; r.z = v.z; r.dir = 3;
		r.flags = v.size > 1 ? RU_BIG : 0;
		r.sheet = v.sheet;
		r.pad[0] = r.pad[1] = 0;
		far_write(FAR(page + 1, TL_RUNITS) + (uint16_t)i * sizeof r, &r, sizeof r);
	}
	fl_corpse(page, i, v.x, v.y, v.z, v.size, v.armor_rule);
	bv_sync(n);
	for (uint8_t k = 0; k < v.size * v.size; k++)
		bv_cell((uint8_t)(v.x + (k & 1)), (uint8_t)(v.y + (k >> 1)), v.z);
	if (type != DT_HE) wait_until(f0, ms + 200);   // _extraFrame 1 и 2
	if (reveal) bv_message(1);               // setUnitDying(false)
}

static void u_get(uint8_t i, unit_t *u)
{
	far_read(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u);
}

// Оглушение (BattleUnit::prepareNewTurn :1705-1708 — юнитам стороны хода −1, мирным — в ход
// пришельцев; SavedBattleGame::reviveUnconsciousUnits :1524-1558): лежащий без сознания 1x1 с
// оглушением меньше здоровья встаёт, если его клетка свободна (соседние клетки оригинал тоже
// пробует — у нас нет), тело (corpseBattle брони) с пола клетки убирается. Вернёт, сколько встало.
// Перенесено из bact2.c (банк 37 полон)
uint8_t ba_stun(uint8_t page, uint8_t side, uint8_t n) __banked
{
	uint8_t up = 0;
	for (uint8_t i = 0; i < n; i++) {
		unit_t u, o;
		u_get(i, &u);
		uint8_t f = u.faction;               // сравнения — с копиями (SDCC 4.5)
		if (u.stun && (f == side || (side == FACTION_HOSTILE && f == FACTION_NEUTRAL)) && (u.size == 1 || u.alive)) u.stun--;
		if (!u.alive && u.hp && u.stun < u.hp && u.size == 1) {
			uint8_t busy = 0;
			for (uint8_t k = 0; k < n && !busy; k++) {
				u_get(k, &o);
				busy = k != i && o.alive && o.x == u.x && o.y == u.y && o.z == u.z;
			}
			rtab_t t;
			r_armors_t ar;
			if (!busy && u.armor_rule != 0xFFFF && rtab_open(RES_RULE_ARMORS, &t) && u.armor_rule < t.n) {
				rtab_get(&t, u.armor_rule, &ar);
				uint16_t body = 0xFFFF;
				if (ar.corpse_battle.n) rtab_tail(&t, ar.corpse_battle.off, &body, 2);
				for (uint16_t k = 0; k < BI_MAX; k++) {      // removeUnconsciousBodyItem
					bitem_t b;
					far_read(FAR(page + 1, TL_BITEMS) + k * sizeof b, &b, sizeof b);
					if (b.owner == BI_GROUND && b.item == body && b.x == u.x && b.y == u.y && b.z == u.z) {
						far_fill(FAR(page + 1, TL_BITEMS) + k * sizeof b, BI_NONE, 1);
						break;
					}
				}
			}
			if (!busy) { u.alive = 1; u.kneel = 0; u.tu = f == side ? u.tu_max : 0; up++; }
		}
		far_write(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
	}
	if (up) fl_rebuild(page);
	return up;
}
