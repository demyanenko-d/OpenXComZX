// Превращение юнитов (банк 17): зомби хриссалида у UFO и тентакулята у TFTD.
// Удар оружием с zombieUnit заражает бойца X-COM или мирного жителя (MeleeAttackBState.cpp:235-246);
// заражённый на ногах превращается сразу после удара (BattlescapeGame::convertInfected, :2087-2105),
// погибший — вместо трупа (UnitDieBState.cpp:228-236); погибший вид со spawnUnit (зомби) — тоже.
// convertUnit (SavedBattleGame.cpp:1115-1169): прежний юнит выбывает, его вещи — на пол, на его месте
// новый пришелец (поправка сложности, лицом туда же, без времени, «больше не выбирать»), в правой
// руке — оружие расы (living weapon). Заражение — память банка (sp_inf), при загрузке боя не хранится.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "str_ids.h"
#include "units.h"
#include "loader.h"
#include "bview.h"
#include "bitems.h"
#include "bequip.h"
#include "bfx.h"
#include "bsprite.h"
#include "deploy.h"
#include "bspawn.h"

extern uint8_t nunits;                   // scr_battle.c (Win1): юнитов миссии

static uint16_t __at(0xBF00) sp_inf[MAX_BUNITS];   // заражён: в кого превратится (#FFFF — нет), до #BF50

void sp_reset(void) __banked
{
	memset(sp_inf, 0xFF, sizeof sp_inf);
}

void sp_infect(uint8_t v, uint16_t weapon) __banked
{
	rtab_t t;
	unit_t u;
	if (v >= MAX_BUNITS || sp_inf[v] != 0xFFFF || !rtab_open(RES_RULE_ITEMS, &t) || weapon >= t.n) return;
	uint16_t z = rtab_word(&t, weapon, offsetof(r_items_t, zombie_unit));
	if (z == RNONE) return;
	far_read(UNITS_FAR + (uint16_t)v * sizeof u, &u, sizeof u);
	if (u.type != 0xFFFF) {                  // не боец — только мирный (race STR_CIVILIAN) без своего spawnUnit
		if (!rtab_open(RES_RULE_UNITS, &t) || u.type >= t.n
		    || rtab_word(&t, u.type, offsetof(r_units_t, race)) != STR_CIVILIAN
		    || rtab_word(&t, u.type, offsetof(r_units_t, spawn_unit)) != RNONE) return;
	}
	sp_inf[v] = z;
}

// В кого превращается юнит i: заражён — в зомби, иначе — spawnUnit его вида; #FFFF — ни в кого
static uint16_t spawn_of(uint8_t i, const unit_t *v)
{
	rtab_t t;
	if (sp_inf[i] != 0xFFFF) return sp_inf[i];
	if (v->type == 0xFFFF || !rtab_open(RES_RULE_UNITS, &t) || v->type >= t.n) return 0xFFFF;
	uint16_t s = rtab_word(&t, v->type, offsetof(r_units_t, spawn_unit));
	return s == RNONE ? 0xFFFF : s;
}

uint8_t sp_convert(uint8_t page, uint8_t i) __banked
{
	unit_t v, a;
	rtab_t t;
	uint8_t n = nunits;
	far_read(UNITS_FAR + (uint16_t)i * sizeof v, &v, sizeof v);
	uint16_t type = spawn_of(i, &v);
	if (type == 0xFFFF || n >= MAX_BUNITS) return 0;
	sp_inf[i] = 0xFFFF;
	v.alive = 0; v.hp = 0;                   // instaKill
	far_write(UNITS_FAR + (uint16_t)i * sizeof v, &v, sizeof v);
	fl_corpse(page, i, v.x, v.y, v.z, v.size, 0xFFFF);   // вещи — на пол, трупа нет
	uint16_t res = aliens_make(&a, type);
	a.x = v.x; a.y = v.y; a.z = v.z; a.dir = v.dir;
	a.tu = 0;                                // setTimeUnits(0)
	a.seen = v.seen;                         // setVisible(visible)
	a.done = 1;                              // dontReselect
	a.node = 0xFFFF;
	a.dset = 0xFF; a.ilevel = 0xFF;          // U_TONODE — цели патруля нет
	a.sheet = res ? aliens_sheet(page, res, a.armor_rule, a.size) : 0;
	far_write(UNITS_FAR + (uint16_t)n * sizeof a, &a, sizeof a);
	nunits = (uint8_t)(n + 1);
	if (rtab_open(RES_RULE_UNITS, &t) && type < t.n) {   // оружие расы в правую руку
		uint16_t w = rtab_word(&t, type, offsetof(r_units_t, living_weapon_item));
		if (w != 0xFFFF) bi_used(be_give(page, bi_count(), n, w));
	}
	us_aim(page, i, nunits, 0);              // прежний — со сцены
	us_aim(page, n, nunits, 0);              // новый — на сцену (вид, клетки)
	return nunits;
}

uint8_t sp_after(uint8_t page, uint8_t i) __banked
{
	unit_t v;
	if (i >= MAX_BUNITS || sp_inf[i] == 0xFFFF) return 0;
	far_read(UNITS_FAR + (uint16_t)i * sizeof v, &v, sizeof v);
	if (!v.alive || !v.hp || v.hp < v.stun) return 0;   // convertInfected: здоровье > 0 и >= оглушения
	return sp_convert(page, i);
}
