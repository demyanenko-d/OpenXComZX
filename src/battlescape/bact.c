// Действия юнитов в бою (банк 36): общее для бойца по команде и для пришельца в его ход.
// Выстрел — бывшая середина shoot() экрана боя (scr_battle.c): банк 31 переполнен, а пришельцу
// (ИИ) нужно то же самое. Юниты — units[] экрана боя дальним доступом (units.h UNITS_FAR).
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "loader.h"
#include "units.h"
#include "bview.h"
#include "bfire.h"
#include "bfx.h"
#include "bitems.h"
#include "bmenu.h"
#include "doors.h"
#include "str_ids.h"
#include "bgren.h"
#include "bact.h"
#include "bai.h"
#include "bproj.h"
#include "game.h"
#include "sfx.h"
#include "bsprite.h"
#include "music.h"
#include "bspawn.h"
#include "bexpl.h"
#include "bsmoke.h"

extern uint8_t nunits;                   // scr_battle.c (Win1): юнитов миссии (растёт при превращении)

extern volatile uint16_t frames;         // crt0.s: кадры по 20 мс

static void u_get(uint8_t i, unit_t *u)
{
	far_read(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u);
}

static void u_set(uint8_t i, const unit_t *u)
{
	far_write(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u);
}

// Юниты для траектории (fu_t) и выстрел из запроса; вернёт число юнитов
static uint8_t fill(const bashot_t *q, fu_t *f, shot_t *s)
{
	unit_t v;
	uint8_t n = q->n > MAX_BUNITS ? MAX_BUNITS : q->n, dir = 0;
	for (uint8_t k = 0; k < n; k++) {
		u_get(k, &v);
		f[k].x = v.x; f[k].y = v.y; f[k].z = v.z;
		f[k].flags = (v.alive ? FU_ALIVE : 0) | (v.size > 1 ? FU_BIG : 0) | (v.kneel ? FU_KNEEL : 0);
		f[k].height = v.kneel ? v.h_kneel : v.h_stand;
		f[k].armor = v.armor_rule;
		if (k == q->shooter) dir = v.dir;
	}
	s->page = q->page; s->cells = q->cells; s->sx = q->sx; s->sy = q->sy; s->sz = q->sz;
	s->shooter = q->shooter; s->n = n; s->tx = q->tx; s->ty = q->ty; s->tz = q->tz;
	s->action = q->action; s->acc = q->acc; s->weapon = q->weapon; s->dir = dir;
	return n;
}

// ba_morale — в bmorale.c (банк 35: этот банк полон)

// Попадание по юниту h (TileEngine::hit): урон с бронёй по стороне — от точки удара (vx, vy, vz),
// мораль; выбывший — со сцены. Стрелок замечен пришельцами и помнится раненым (gotHit)
static uint8_t is_player(uint8_t i)
{
	return far_byte(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, faction)) == FACTION_PLAYER;
}

// xp — опыт бьющего бойца за попадание по пришельцу (EXP_FIRE / EXP_MELEE)
static void hurt(uint8_t page, uint8_t n, uint8_t shooter, uint8_t h, int16_t vx, int16_t vy, int16_t vz,
		 uint16_t power, uint8_t type, uint8_t height, uint8_t xp)
{
	unit_t v;
	u_get(h, &v);
	if (v.faction == FACTION_HOSTILE && is_player(shooter)) ba_exp(shooter, xp);
	dmg_t d;
	uint8_t hs = v.size * 8;
	d.power = power; d.type = type;
	d.rx = vx - ((int16_t)v.x * 16 + hs); d.ry = vy - ((int16_t)v.y * 16 + hs);
	d.rz = vz - (int16_t)v.z * 24;
	d.dir = v.dir; d.height = height; d.armor_rule = v.armor_rule;
	memcpy(d.armor, v.armor, 5);
	d.hp = v.hp; d.stun = v.stun;
	d.wu = v.faction == FACTION_PLAYER && h < MAX_UNITS ? h : 0xFF;   // раны — бойцам X-COM (isWoundable)
	d.page = page;
	uint8_t adj = fire_damage(&d);
	memcpy(v.armor, d.armor, 5);
	v.hp = d.hp; v.stun = d.stun;
	uint16_t loss = (uint16_t)adj * ((110 - v.bravery) / 10) / 10 + d.mor;
	v.mor = loss >= v.mor ? 0 : (uint8_t)(v.mor - loss);
	uint8_t dead = !v.hp || v.stun >= v.hp;
	if (dead) v.alive = 0;
	if (v.faction == FACTION_HOSTILE) {          // попал в пришельца — его заметили (ProjectileFlyBState:794)
		ai_tss[shooter] = 0;
		if (shooter < 16) ai_hitby[h] |= (uint16_t)1 << shooter;   // setWasHitBy
	} else ai_hitby[h] = 1;                      // hitState
	u_set(h, &v);
	if (dead) {
		if (!v.hp) ba_morale(h, shooter, n);     // гибель, не оглушение
		ba_kill(page, h, n, type);         // падение (UnitDieBState) — bdie.c
	}
}

uint8_t ba_shot(const bashot_t *q) __banked
{
	rtab_t t;
	r_items_t w;
	if (!rtab_open(RES_RULE_ITEMS, &t) || q->weapon >= t.n) return 0xFF;
	rtab_get(&t, q->weapon, &w);
	uint16_t power = w.power;
	uint8_t type = w.damage_type;
	if (q->ammo != 0xFFFF && q->ammo < t.n) {   // мощность и тип урона — обоймы
		rtab_get(&t, q->ammo, &w);
		power = w.power; type = w.damage_type;
	}
	fu_t f[MAX_BUNITS];
	shot_t s;
	uint8_t n = fill(q, f, &s);
	fire_shot(&s, f);
	{                                            // полёт пули и вспышка (bfx.c), урон — после
		fxshot_t x;
		x.page = q->page; x.shooter = q->shooter; x.sz = q->sz; x.weapon = q->weapon; x.ammo = q->ammo;
		x.ox = s.ox; x.oy = s.oy; x.oz = s.oz; x.ex = s.vx; x.ey = s.vy; x.ez = s.vz;
		fx_shot(&x);
	}
	if (bp_shot(q, &s)) return 0xFF;            // со взрывчаткой — площадной взрыв (bproj.c, банк 42)
	if (s.res >= V_FLOOR && s.res <= V_OBJECT) {   // в местность: TileEngine::hit — часть может разрушиться (bexpl.c)
		exreq_t e;
		e.page = q->page; e.cells = q->cells; e.sx = q->sx; e.sy = q->sy; e.sz = q->sz; e.n = nunits;
		ex_hit_tile(&e, s.vx, s.vy, s.vz, (uint8_t)s.res, power);
		return 0xFF;
	}
	if (s.res != V_UNIT || s.hit == 0xFF) return 0xFF;
	hurt(q->page, n, q->shooter, s.hit, s.vx, s.vy, s.vz, power, type, f[s.hit].height, EXP_FIRE);
	// TileEngine.cpp:1173-1180: выбыл от пули (не STUN / HE / IN / MELEE) юнит со specab 1 или 3 — взрыв
	unit_t v;
	u_get(s.hit, &v);
	if (!v.alive && v.type != 0xFFFF && type != 6 && type != 3 && type != 2 && type != 7
	    && rtab_open(RES_RULE_UNITS, &t) && v.type < t.n) {
		uint8_t sa = (uint8_t)rtab_word(&t, v.type, offsetof(r_units_t, specab));
		if (sa == 1 || sa == 3) {
			exreq_t e;
			e.page = q->page; e.cells = q->cells; e.sx = q->sx; e.sy = q->sy; e.sz = q->sz; e.n = nunits;
			ex_unit(&e, s.hit, q->shooter);
		}
	}
	return s.hit;
}

// Удар (MeleeAttackBState::resolveHit, :224-281): шанс — accuracyMelee (· melee, если skillApplied) · поправка на
// здоровье и раны (getAccuracyModifier); сила — meleePower
// (оглушение — приклад), у оружия ближнего боя — его мощность и тип урона; strengthApplied — плюс
// сила; точка удара — у цели со смещением к бьющему (броня — с его стороны). Цель — юнит в клетке
// (tx, ty, tz); вернёт его номер (#FF — промах или никого)
static uint8_t melee_target(const bashot_t *a)
{
	for (uint8_t i = 0; i < a->n; i++) {
		unit_t o;
		u_get(i, &o);
		if (i != a->shooter && o.alive && o.z == a->tz && (uint8_t)(a->tx - o.x) < o.size && (uint8_t)(a->ty - o.y) < o.size) return i;
	}
	return 0xFF;
}

// BattleUnit::getAccuracyModifier (:1548-1571): 25 · здоровье / максимум + 75 − 10 · раны головы и руки с оружием (у
// двуручного — обеих), не меньше 10; раны — только у бойцов X-COM (bfire.h TV_WOUNDS). Рука — та, где оружие удара
static uint16_t acc_mod(const bashot_t *a, const unit_t *u, const r_items_t *w)
{
	int16_t m = u->hp_max ? 25 * (int16_t)u->hp / u->hp_max + 75 : 100;
	if (a->shooter < MAX_UNITS) {
		uint8_t wd[6], n;
		bitem_t b;
		far_read(WOUNDS_AT(a->page, a->shooter), wd, 6);
		n = wd[0];
		if (w->flags & ITEMS_F_TWO_HANDED) n += wd[2] + wd[3];
		else n += (bi_hand(a->page, a->shooter, 1, &b) && b.item == a->weapon) ? wd[2] : wd[3];
		m -= 10 * (int16_t)n;
	}
	return m < 10 ? 10 : (uint16_t)m;
}

static uint8_t melee(const bashot_t *a, const unit_t *u, const r_items_t *w, uint8_t h)
{
	uint16_t acc = w->accuracy_melee;            // getFiringAccuracy(BA_HIT): навык — если skillApplied
	if (w->flags & ITEMS_F_SKILL_APPLIED) acc = acc * u->melee / 100;
	acc = acc * acc_mod(a, u, w) / 100;
	// MeleeAttackBState::performMeleeAttack (:197): поза прицеливания, пока играет meleeAnimation (затем
	// ExplosionBState.cpp:299 aim(false))
	us_aim(a->page, a->shooter, a->n, 1);
	sfx_at(a->tx, a->ty);
	sfx_bat(w->melee_sound);                     // MeleeAttackBState.cpp:201-207
	// кадры удара (meleeAnimation HIT.PCK) в середину цели, если отряд видит хоть одного; нет кадров — пауза
	unit_t tv;
	u_get(h, &tv);
	if ((u->seen || tv.seen) && !fx_melee(a->page, (int16_t)a->tx * 16 + 8, (int16_t)a->ty * 16 + 8, (int16_t)a->tz * 24 + UNIT_H(&tv) / 2, a->weapon))
		for (uint16_t f0 = frames; (uint16_t)(frames - f0) < 10; ) { mus_fill(); __asm__("halt"); }
	us_aim(a->page, a->shooter, a->n, 0);
	fs_burnfloor(a->shooter, a->tx, a->ty, a->tz, 15);   // жжёт клетку цели (MeleeAttackBState.cpp:139-142)
	if (rng_range(0, 99) >= acc) return 0xFF;
	sfx_at(a->tx, a->ty);
	sfx_bat(w->melee_hit_sound);                 // :264-266
	if (w->battle_type == BT_MELEE) sp_infect(h, a->weapon);   // zombieUnit оружия — заразить (:235-246)
	uint16_t power = w->melee_power;
	uint8_t type = 6;                            // DT_STUN
	if (w->battle_type == BT_MELEE) { power = w->power; type = w->damage_type; }
	if (w->flags & ITEMS_F_STRENGTH_APPLIED) power += u->strength;
	unit_t v;
	u_get(h, &v);
	int8_t sx = (int8_t)(u->x > a->tx ? 1 : u->x < a->tx ? -1 : 0), sy = (int8_t)(u->y > a->ty ? 1 : u->y < a->ty ? -1 : 0);
	hurt(a->page, a->n, a->shooter, h, (int16_t)a->tx * 16 + 8 + sx, (int16_t)a->ty * 16 + 8 + sy,
	     (int16_t)a->tz * 24 + UNIT_H(&v) / 2, power, type, UNIT_H(&v), EXP_MELEE);
	sp_after(a->page, h);                        // convertInfected (MeleeAttackBState.cpp:186)
	return h;
}

// Для bact2.c (банк 37: ba_fire и бросок вынесены — банк 36 был полон)
uint8_t ba_fill(const bashot_t *q, fu_t *f, shot_t *s) __banked
{
	return fill(q, f, s);
}

// Удар: go = 0 — только кто в клетке цели (#FF — никого), иначе — сам удар по нему
uint8_t ba_melee(const bashot_t *a, const unit_t *u, const r_items_t *w, uint8_t go) __banked
{
	uint8_t h = melee_target(a);
	if (go && h != 0xFF) melee(a, u, w, h);
	return h;
}

