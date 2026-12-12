// Решения ИИ (банк 16): режимы AIModule оригинала (REF/OpenXcom/src/Battlescape/AIModule.cpp) —
// патруль, засада, бой, бегство. Выбор режима — think (:247-301) и evaluateAIMode (:1192-1439),
// бегство в укрытие — setupEscape (:788-981), засада — setupAmbush (:588-699), патруль —
// setupPatrol (:415-579, перенесён из bai.c). Бой (выстрел, граната, удар) — bai.c, банк 36: он
// сообщает, может ли атаковать (setupAttack), и исполняет решение. Банк 36 полон — поэтому здесь;
// оценка клеток бегства, засады и точки выстрела — bcover.c (банк 19: в банке 16 не поместилась).
//
// Цена: оценка клеток идёт по таблицам одной волны поиска пути вокруг юнита (окно ±10 —
// Pathfinding::findReachable, pf_reach_cost), путь к выбранной клетке — из неё же (pf_back).
// Обзор клетки (getSpottingUnits) — линии взгляда бойцов, которых пришелец знает, и только для
// клеток, которые ещё могут обойти лучшую по очкам (итог тот же, что у полного перебора).
// Бегство и засада считаются раз на юнит, ход и клетку (_escapeTUs, _ambushTUs: сброс — шаг,
// AIModule::reset в начале хода X-COM).
//
// Упрощено против оригинала (findings_log 2026-12-04):
//   - findFirePoint — только в режиме боя (setupAttack в оригинале ищет точку на каждом решении, и
//     её ГСЧ тратится в любом режиме); линия «могу стрелять» — линия взгляда (vis_pair), не canTargetUnit;
//   - разбег (charging) помнится между ходами, но цель — только видимая сейчас ближайшая или известная
//     на своём этаже (bai.c melee_ai);
//   - нет огня и «опасных» клеток (FIRE_PENALTY, getDangerous), базы
//     (STR_BASE_DEFENSE), lastCover (в OpenXcom его никто не ставит);
//   - засада: «враг дойдёт до узла» — по одной волне от врага (окно вокруг него и юнита ±10), а
//     «враг не видит узел» — тот же getSpottingUnits (бойцы в 20 клетках), без отдельной линии от
//     _aggroTarget дальше 20 клеток;
//   - случайный порядок 121 клетки бегства (RNG::shuffle) — шаг, взаимно простой с 121;
//   - ГСЧ не тратится, когда выбор предрешён (одна ненулевая ставка, обязательный бой).
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "units.h"
#include "bitems.h"
#include "vision.h"
#include "pathfind.h"
#include "mapgen.h"
#include "doors.h"
#include "bai.h"
#include "bescape.h"
#include "bthink.h"

#define TSS_FAR   FAR(0xED, 0x3F40)       // ai_tss (bai.h) — память банка 36
#define CHEAT_TURN 20                     // AlienDeployment::_cheatTurn по умолчанию

// Память банка (tools/build.ps1 ram = #BF00): код — до #BEFF
// сохранение боя (bsave.c reg[]) копирует эту память по адресу — двигать только вместе с ним (#BF00..#BF5F)
static uint8_t __at(0xBF00) th_mode[MAX_BUNITS];   // AIModule::_AIMode
static uint8_t __at(0xBF28) th_dbg;      // сценарии: режим + 1 вместо выбора (bthink.h)
static uint8_t __at(0xBF29) th_a;        // для кого посчитаны бегство и засада (#FF — ни для кого),
static uint8_t __at(0xBF2A) th_turn;     //   в какой ход
static uint8_t __at(0xBF2B) th_ux;       //   и в какой клетке
static uint8_t __at(0xBF2C) th_uy;
static uint8_t __at(0xBF2D) th_esc;      // бегство: 0 — не считали, иначе цель th_ex, th_ey (#FF — нет)
static uint8_t __at(0xBF2E) th_ex;
static uint8_t __at(0xBF2F) th_ey;
static uint8_t __at(0xBF30) th_amb;      // засада: 0 — не считали, 1 — места нет, 2 — th_ax, th_ay,
static uint8_t __at(0xBF31) th_ax;       //   лицом th_af (#FF — куда стоял)
static uint8_t __at(0xBF32) th_ay;
static uint8_t __at(0xBF33) th_af;
static uint8_t __at(0xBF34) th_fp;       // точка выстрела: 0 — не считали, 1 — нет, 2 — th_fx, th_fy,
static uint8_t __at(0xBF35) th_fx;       //   лицом th_ff
static uint8_t __at(0xBF36) th_fy;
static uint8_t __at(0xBF37) th_ff;
static uint8_t __at(0xBF38) th_chg[MAX_BUNITS];   // цель разбега (BattleUnit::_charging), #FF — нет; до #BF5F
extern uint8_t ba_dq_n;                  // очередь окон о бойцах (bdie.c, #BFE0)


static void u_get(uint8_t i, unit_t *u) { far_read(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u); }

// TileEngine::distance: корень вверх
static uint8_t dist(int16_t dx, int16_t dy)
{
	uint16_t v = (uint16_t)(dx * dx + dy * dy), r = 0;
	for (uint16_t b = 0x80; b; b >>= 1) if ((r | b) * (r | b) <= v) r |= b;
	if (r * r < v) r++;
	return (uint8_t)r;
}

void ai_think_init(void) __banked
{
	memset(th_mode, TH_PATROL, MAX_BUNITS);
	memset(th_chg, 0xFF, MAX_BUNITS);
	th_dbg = 0;
	th_a = 0xFF;
	ba_dq_n = 0;
}

// Засада найдена (_ambushTUs): считается по первому спросу — когда есть известные враги и нет
// оружия ближнего боя (think :225)
static uint8_t amb_ok(th_t *t, const think_t *q)
{
	if (!th_amb && t->known && !(q->wpn & TH_MELEE)) {
		uint8_t r[3];
		th_amb = 1;
		if (cv_ambush(t, q->snap, r)) th_amb = 2;
		th_ax = r[0]; th_ay = r[1]; th_af = r[2];   // нет места — для сценариев: кандидатов, дошедших, видимых
	}
	return th_amb == 2;
}

// Точка выстрела найдена (findFirePoint): считается по первому спросу — раз на юнит, ход и клетку
static uint8_t fire_ok(th_t *t, const think_t *q)
{
	if (!th_fp) {
		uint8_t r[3];
		th_fp = 1;
		if (cv_fire(t, q->snap, r)) th_fp = 2;
		th_fx = r[0]; th_fy = r[1]; th_ff = r[2];   // нет точки — для сценариев: клеток, видна ли цель, очки
	}
	return th_fp == 2;
}

// Патруль (setupPatrol, AIModule.cpp:415-579): цель — узел _toNode (U_TONODE), пока не дошёл — она
// помнится между ходами; дошёл — узел становится «откуда» (u->node), новая цель — связанный с ним
// узел, иначе любой; до 5 попыток найти узел, к которому есть путь. В OpenXcom путь полный, и юнит
// идёт по нему, пока хватает TU; у нас поиск — в пределах времени юнита и только в малом окне
// вокруг начала и цели (pf_near_once), а не дошли — к достижимой клетке, ближайшей к узлу
// (pf_partial_once): полный путь стоил ~48 кадров, второй заход по окну 64x64 — до 350. Уже стоит
// в ближайшей — другой узел
static uint8_t patrol(th_t *t, uint8_t *path, uint8_t max)
{
	const aictx_t *c = t->c;
	unit_t *u = &t->u;
	far_t np;
	uint16_t nn = mapgen_nodes(&np), to = U_TONODE(u);
	bnode_t b;
	uint8_t n = 0;
	if (!nn) return 0;
	if (to < nn) {
		far_read(np + (uint32_t)to * sizeof b, &b, sizeof b);
		if (b.x == u->x && b.y == u->y && b.z == u->z) { u->node = to; to = 0xFFFF; }   // дошёл
	} else to = 0xFFFF;
	for (uint8_t tries = 0; tries < 5 && !n; tries++) {
		if (to == 0xFFFF) {
			if (u->node < nn) {
				far_read(np + (uint32_t)u->node * sizeof b, &b, sizeof b);
				uint16_t links[5];
				uint8_t nk = 0;
				for (uint8_t k = 0; k < 5; k++) if (b.link[k] < nn) links[nk++] = b.link[k];
				if (nk) to = links[rng_range(0, nk - 1)];
			}
			if (to == 0xFFFF) to = rng_range(0, nn - 1);
		}
		far_read(np + (uint32_t)to * sizeof b, &b, sizeof b);
		// пришельцы не идут под свою гранату (:1321; опасная зона хода — bai.c), мирные — идут
		if (b.x != 0xFF && b.z == u->z && !(b.type & NT_DANGEROUS)
		    && !(u->faction == FACTION_HOSTILE && ai_in_danger(b.x, b.y, b.z))) {   // getPatrolNode :1318
			pf_req_t r;
			r.cells = c->cells; r.sx = c->sx; r.sy = c->sy; r.z = u->z; r.sz = c->sz;
			r.fx = u->x; r.fy = u->y; r.tx = b.x; r.ty = b.y;
			r.budget = u->tu; r.step = TH_STEP; r.page = c->page;
			pf_near_once();
			pf_partial_once();
			n = pf_find(&r, path, max);
		}
		if (!n) to = 0xFFFF;
	}
	U_TONODE(u) = to;
	far_write(UNITS_FAR + (uint16_t)t->a * sizeof *u, u, sizeof *u);
	return n;
}

// Путь к клетке решения: из волны вокруг юнита, если она цела, иначе поиск с тем же окном
static uint8_t go(th_t *t, uint8_t x, uint8_t y, uint8_t *path, uint8_t max)
{
	if (t->wave) return pf_back(x, y, path, max);
	const aictx_t *c = t->c;
	pf_req_t r;
	r.cells = c->cells; r.sx = c->sx; r.sy = c->sy; r.z = t->u.z; r.sz = c->sz;
	r.fx = t->u.x; r.fy = t->u.y; r.tx = x; r.ty = y;
	r.budget = t->u.tu; r.step = TH_STEP; r.page = c->page;
	pf_near_once();
	pf_margin_once(TH_WIN);
	return pf_find(&r, path, max);
}

static uint16_t pct(uint16_t v, uint8_t p) { return (uint16_t)((uint32_t)v * p / 100); }

// Выбор режима (evaluateAIMode :1192-1439): ставки патруля, засады, боя и бегства по здоровью,
// агрессии, тем, кто видит юнит, и видимым врагам; затем проверка выбранного и запасные режимы
static uint8_t evaluate(th_t *t, const think_t *q, uint8_t mode, uint8_t ag)
{
	const unit_t *u = &t->u;
	uint8_t melee = q->wpn & TH_MELEE, rifle = q->wpn & TH_RIFLE, chg = th_chg[t->a] != 0xFF;
	if (chg && q->canatk) return TH_COMBAT;  // разбег и есть атака — бой без оценки (:1194-1198)
	uint16_t esc = melee ? 12 : 15, amb = 12, com = 20, pat = t->vis ? 15 : 30;
	if (u->faction == FACTION_HOSTILE && (u->tu > u->tu_max / 2 || chg)) esc = 5;
	if (t->spot) pat = 0;
	// засада имеет смысл только с огнестрельным и не вплотную к видимому врагу (:1225-1232, :1335):
	// иначе её не ищем вовсе — ставка всё равно 0
	if (!rifle || t->cheat || (t->vis && t->close < 5) || !amb_ok(t, q)) {
		amb = 0;
		if (melee) com = pct(com, 130);
	}
	if (t->known) {
		if (t->known == 1) com = pct(com, 120);
		if (!t->kx) esc = 0;                  // selectClosestKnownEnemy — только бойцы X-COM
	} else if (u->faction == FACTION_HOSTILE) com = esc = 0;
	switch (mode) {
	case TH_PATROL: pat = pct(pat, 110); break;
	case TH_AMBUSH: amb = pct(amb, 110); break;
	case TH_COMBAT: com = pct(com, 110); break;
	default:        esc = pct(esc, 110); break;
	}
	uint8_t hp = u->hp, hm = u->hp_max;
	if (hp < hm / 3) { esc = pct(esc, 170); com = pct(com, 60); amb = pct(amb, 75); }
	else if (hp < 2 * (hm / 3)) { esc = pct(esc, 140); com = pct(com, 80); amb = pct(amb, 80); }
	else if (hp < hm) esc = pct(esc, 110);
	switch (ag) {
	case 0: esc = pct(esc, 140); com = pct(com, 70); break;
	case 1: amb = pct(amb, 110); break;
	case 2: com = pct(com, 140); esc = pct(esc, 70); break;
	default: {                                // Clamp(1.2 + a/10), Clamp(0.9 - a/10) в 0.1..2.0
		int16_t kc = 12 + ag, ke = 9 - (int16_t)ag;
		com = pct(com, (uint8_t)(10 * (kc > 20 ? 20 : kc)));
		esc = pct(esc, (uint8_t)(10 * (ke < 1 ? 1 : ke)));
	}
	}
	if (mode == TH_COMBAT) amb = pct(amb, 150);
	if (t->spot) { esc = 10 * esc * (t->spot + 10) / 100; com = 5 * com * (t->spot + 20) / 100; }
	else esc /= 2;
	if (t->vis) com = 10 * com * (t->vis + 10) / 100;
	amb = th_amb == 2 ? pct(amb, 170) : 0;
	if (!melee && !rifle && !u->psi_skill && bi_grenade(t->c->page, t->a, 0) == 0xFFFF) com = amb = 0;
	if (t->cheat || chg) mode = TH_COMBAT;    // пришельцы «жульничают» или разбег — только бой (:1390)
	else {
		uint16_t sum = pat + amb + esc + com, d = 1;
		uint8_t nz = (pat != 0) + (amb != 0) + (esc != 0) + (com != 0);
		if (nz > 1) d = rng_range(1, sum);    // одна ставка (или ни одной — патруль) — исход предрешён
		mode = d <= esc ? TH_ESCAPE : d <= esc + amb ? TH_AMBUSH : d <= esc + amb + com ? TH_COMBAT : TH_PATROL;
	}
	// проверка решения и запасные режимы (:1396-1438)
	if (mode == TH_COMBAT) {
		// атаки нет — точка выстрела по известной цели (:1398-1412; selectRandomTarget — любая известная)
		if (q->canatk || (t->known && fire_ok(t, q))) return mode;
		mode = TH_PATROL;
	}
	if (mode == TH_PATROL) {
		far_t np;
		if (mapgen_nodes(&np)) return mode;   // _toNode
		mode = TH_AMBUSH;
	}
	if (mode == TH_AMBUSH && amb_ok(t, q)) return mode;
	return TH_ESCAPE;
}

uint8_t ai_think(const aictx_t *c, uint8_t a, think_t *q, uint8_t *path, uint8_t max) __banked
{
	th_t t;
	unit_t *u = &t.u;
	t.c = c; t.a = a; t.wave = 0;
	u_get(a, u);
	q->face = 0xFF; q->fl = 0;
	q->mode = TH_PATROL;
	uint8_t f = u->faction;                   // сравнения — с копиями (SDCC 4.5)
	if (f == FACTION_NEUTRAL) {               // мирный: на виду у пришельцев бежит (bescape.c), иначе патруль
		if (q->moved) return 0;
		uint8_t n = ai_escape(c, a, path, max);
		return n ? n : patrol(&t, path, max);
	}
	{                                         // бегство и засада — заново для другого юнита, хода, клетки
		uint8_t ta = th_a, tt = th_turn, tx = th_ux, ty = th_uy;
		if (ta != a || tt != c->turn || tx != u->x || ty != u->y) {
			th_a = a; th_turn = c->turn; th_ux = u->x; th_uy = u->y;
			th_esc = th_amb = th_fp = 0;
		}
	}
	rtab_t tr;
	uint8_t intel = 2, ag = 1;               // бойцу под контролем — как BattleUnit(Soldier)
	if (u->type != 0xFFFF && rtab_open(RES_RULE_UNITS, &tr) && u->type < tr.n) {
		intel = (uint8_t)rtab_word(&tr, u->type, offsetof(r_units_t, intelligence));
		ag = (uint8_t)rtab_word(&tr, u->type, offsetof(r_units_t, aggression));
	}

	// Разведка (think :147-149): известные цели, видимые, кто видит юнит
	uint8_t live = 0;
	t.known = t.kx = t.vis = t.spot = 0;
	for (uint8_t i = 0; i < c->n; i++) {
		unit_t x;
		u_get(i, &x);
		vu_t *v = &t.v[i];
		v->x = x.x; v->y = x.y; v->z = x.z; v->dir = x.dir;
		v->flags = (x.alive ? VU_ALIVE : 0) | (x.size > 1 ? VU_BIG : 0) | VU_H(UNIT_H(&x));
		uint8_t xf = x.faction, k = 0;
		if (x.alive && xf == FACTION_HOSTILE) live++;
		if (x.alive && x.stun < x.hp && xf != f && far_byte(TSS_FAR + i) <= intel) {
			k = K_KNOWN;
			if (xf == FACTION_PLAYER) k |= K_XCOM;
		}
		t.kn[i] = k;
	}
	{                                         // цель разбега выбыла — разбега нет (think :156-159)
		uint8_t ch = th_chg[a];
		if (ch < c->n && !(t.v[ch].flags & VU_ALIVE)) th_chg[a] = 0xFF;
	}
	uint8_t turn = c->turn;
	t.cheat = f == FACTION_HOSTILE && (turn > CHEAT_TURN || (turn > CHEAT_TURN / 2 && live <= 2));
	for (uint8_t i = 0; i < c->n; i++) {
		if (!t.kn[i]) continue;
		t.known++;
		if (t.kn[i] & K_XCOM) { t.kx++; if (vis_pair(t.v, c->n, i, a, 0)) t.spot++; }
	}
	t.vis = q->nvis;                          // видимых — считал bai.c (attack)
	t.close = 100;
	if (q->tg < c->n) t.close = dist((int16_t)t.v[q->tg].x - u->x, (int16_t)t.v[q->tg].y - u->y);
	// Пересмотреть режим? (think :247-276). В патруле без врагов оценка дала бы патруль — её нет
	uint8_t mode = th_mode[a], ev = 0;
	switch (mode) {
	case TH_PATROL: ev = t.spot || t.vis || t.known; break;
	case TH_AMBUSH: ev = !(q->wpn & TH_RIFLE) || !amb_ok(&t, q) || t.vis; break;
	case TH_COMBAT:                           // setupAttack: атаки нет, а видят юнит или повезло — точка выстрела
		ev = !q->canatk && !((t.spot || ag < (uint8_t)rng_range(0, 3)) && t.known && fire_ok(&t, q));
		break;
	default:        ev = !t.spot || !t.known; break;
	}
	if (t.spot > 2 || u->hp < 2 * u->hp_max / 3) ev = 1;
	if (t.cheat && mode != TH_COMBAT) ev = 1;
	{
		uint8_t d = th_dbg;
		if (d) { th_dbg = 0; mode = (uint8_t)(d - 1); ev = 0; }
	}
	if (ev) mode = evaluate(&t, q, mode, ag);
	th_mode[a] = mode;
	q->mode = mode;
	if (mode != TH_COMBAT) th_chg[a] = 0xFF;  // патруль, засада, бегство — разбега нет (think :308-365)
	// Исполнение (think :303-389): идти можно раз за ход (патруль) или два (засада и бегство после
	// оборванного пути)
	uint8_t mv = q->moved;
	switch (mode) {
	case TH_PATROL:
		return mv ? 0 : patrol(&t, path, max);
	case TH_AMBUSH:
		if (mv > 1 || !amb_ok(&t, q)) return 0;
		{
			uint8_t ax = th_ax, ay = th_ay;     // сравнения — с копиями (SDCC 4.5)
			if (ax == u->x && ay == u->y) return 0;   // уже на месте — ждёт (BA_NONE)
			q->face = th_af;
			q->fl = TH_FINAL;
			return go(&t, ax, ay, path, max);
		}
	case TH_ESCAPE:
		if (mv > 1) return 0;
		if (!th_esc) {
			uint8_t xy[2];
			th_esc = 1;
			th_ex = cv_escape(&t, xy) ? xy[0] : 0xFF;
			th_ey = xy[1];
		}
		{
			uint8_t ex = th_ex, ey = th_ey;
			if (ex == 0xFF || (ex == u->x && ey == u->y)) return 0;
			q->fl = TH_FINAL | TH_HIDE | TH_DESP;
			return go(&t, ex, ey, path, max);
		}
	case TH_COMBAT:                           // атака — bai.c; нет её — к точке выстрела (findFirePoint)
		if (q->canatk || mv > 3 || !fire_ok(&t, q)) return 0;
		q->face = th_ff;
		return go(&t, th_fx, th_fy, path, max);
	}
	return 0;
}
