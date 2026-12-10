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
#include "bstats.h"
#include "sfx.h"
#include "text.h"
#include "str_ids.h"
#include "mapgen.h"
#include "bspawn.h"

extern volatile uint16_t frames;         // crt0.s: кадры по 20 мс
extern uint8_t hid_on;                   // scr_battle.c: вместо карты — «Hidden Movement»

// Окна о бойцах X-COM после падения (UnitDieBState.cpp:184-201, InfoboxOKState): без сознания —
// STR_HAS_BECOME_UNCONSCIOUS, умер от ран (DT_NONE) — STR_HAS_DIED_FROM_A_FATAL_WOUND; убитым окна нет
// (battleNotifyDeath выключен). Очередь — память банка 16 (за bthink.c); сбрасывает ai_think_init
uint8_t __at(0xBFE0) ba_dq_n;
static uint8_t __at(0xBFE1) dq[MAX_UNITS];   // номер юнита | #80 — умер от ран
#define DQ_DIED 0x80

uint8_t ba_msg(char *buf) __banked
{
	if (!ba_dq_n) return 0;
	uint8_t e = dq[0];
	ba_dq_n--;
	for (uint8_t k = 0; k < ba_dq_n; k++) dq[k] = dq[k + 1];
	unit_t v;
	far_read(UNITS_FAR + (uint16_t)(e & 0x3F) * sizeof v, &v, sizeof v);
	char name[48];
	uint8_t fem = stats_name(v.sol, v.type, 0, name);
	str_fmt(buf, str_get((e & DQ_DIED) ? STR_HAS_DIED_FROM_A_FATAL_WOUND_MALE + fem : STR_HAS_BECOME_UNCONSCIOUS_MALE + fem), name, "");
	return 1;
}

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

// UnitDieBState::playDeathSound (:339-350): боец — deathMale / deathFemale правил солдата (один из
// подряд идущих наугад: счётчик кадров, не ГСЧ боя), прочие — deathSound вида
static void die_sound(const unit_t *v)
{
	rtab_t t;
	uint8_t id = 0xFF, k = 1;
	if (v->type == 0xFFFF) {
		char nm[48];
		uint8_t fem = stats_name(v->sol, 0xFFFF, 0, nm);
		if (!rtab_open(RES_RULE_SOLDIERS, &t) || !t.n) return;
		r_soldiers_t s;
		rtab_get(&t, 0, &s);
		id = fem ? s.death_female : s.death_male;
		k = fem ? s.death_female_n : s.death_male_n;
	} else if (rtab_open(RES_RULE_UNITS, &t) && v->type < t.n)
		id = (uint8_t)rtab_word(&t, v->type, offsetof(r_units_t, death_sound));
	sfx_at(v->x, v->y);
	if (id != 0xFF) sfx_bat((int16_t)id + (k > 1 ? (uint8_t)frames % k : 0));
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
		die_sound(&v);                       // startFalling
		for (uint8_t p = 1; p <= df; p++) {  // startFalling, keepFalling: фаза на такт
			ms += 100;
			wait_until(f0, ms);
			if (vis) show(page, i, n, &v, p);
		}
		ms += 100;                           // фаза дошла до deathFrames: выбыл
		wait_until(f0, ms);
	}
	if (type == DT_HE && !v.hp) die_sound(&v);     // :216-219 (оглушённого — без крика)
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
	if (v.faction == FACTION_HOSTILE) {          // UnitDieBState.cpp:101-112: узлы рядом (distanceSq < 4) —
		far_t np;                                //   TYPE_DANGEROUS, патруль туда не идёт (bthink.c)
		uint16_t nn = mapgen_nodes(&np);
		for (uint16_t k = 0; k < nn; k++) {
			uint8_t b[4];                        // x, y, z, type (bnode_t)
			far_t at = np + (uint32_t)k * sizeof(bnode_t);
			far_read(at, b, 4);
			if (b[0] == 0xFF) continue;          // пустышка
			int16_t dx = (int16_t)b[0] - v.x, dy = (int16_t)b[1] - v.y, dz = (int16_t)b[2] - v.z;
			if (dx * dx + dy * dy + dz * dz < 4) { b[3] |= NT_DANGEROUS; far_write(at + 3, b + 3, 1); }
		}
	}
	uint8_t cn = sp_convert(page, i);        // UnitDieBState.cpp:228-236: есть в кого — превращается (bspawn.c)
	if (cn) n = cn;
	else {
		if (v.type == 0xFFFF && (v.hp || type == 0) && ba_dq_n < MAX_UNITS)   // боец X-COM: getOriginalFaction
			dq[ba_dq_n++] = i | (v.hp ? 0 : DQ_DIED);
		fl_corpse(page, i, v.x, v.y, v.z, v.size, v.armor_rule);
	}
	bv_sync(n);
	for (uint8_t k = 0; k < v.size * v.size; k++)
		bv_cell((uint8_t)(v.x + (k & 1)), (uint8_t)(v.y + (k >> 1)), v.z);
	if (type != DT_HE) wait_until(f0, ms + 200);   // _extraFrame 1 и 2
	if (reveal) bv_message(1);               // setUnitDying(false)
}
