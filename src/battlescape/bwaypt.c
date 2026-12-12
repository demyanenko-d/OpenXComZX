// Взрывное оружие пришельца (банк 14; из bai.c — банк 36 полон): граната (grenadeAction, getNodeOfBestEfficacy) и
// путевые точки ракеты (AIModule::wayPointAction, AIModule.cpp:1674-1755): путь от стрелка к
// цели — шагами поиска пути; на каждом шаге линия с проверкой вокселей (calculateLine) от центра текущей клетки
// к последней точке. Упёрлась в стену, пол или объект — точка на прошлой клетке пути; упёрлась в юнит в текущей
// клетке, и это цель, — точка в цели. Точек не больше max. Высота точки — середина клетки (z · 24 + 16); путь
// поиска пути — по этажу стрелка (ступени и падение у оригинала дают направления вверх-вниз — у нас нет).
// Память банка не нужна: всё на стеке.
#include <stdint.h>
#include <stddef.h>
#include "far.h"
#include "units.h"
#include "bact.h"
#include "bfire.h"
#include "res.h"
#include "res_ids.h"
#include "game.h"
#include "pathfind.h"
#include "bproj.h"
#include "bmenu.h"
#include "doors.h"
#include "mapgen.h"
#include "bwaypt.h"
#include "../map.h"

#define PATH_N 48
#define TSS_FAR FAR(0xED, 0x3F40)        // bai.c ai_tss — память банка 36

uint8_t ba_fill(const bashot_t *q, fu_t *f, shot_t *s) __banked;   // bact.c

static const int8_t wdx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, wdy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };

uint8_t wp_plan(const bashot_t *a, uint8_t tgt, const uint8_t *path, uint8_t np, uint8_t max, uint8_t *out) __banked
{
	fu_t f[MAX_BUNITS];
	shot_t s;
	uint8_t n = ba_fill(a, f, &s), me = a->shooter, nw = 0;
	if (!fire_setup(&s, f)) return 0;
	uint8_t cx = f[me].x, cy = f[me].y, z = f[me].z, lx = cx, ly = cy;
	int16_t p[6], l[3];
	for (uint8_t k = 0; k < np && nw < max; k++) {
		uint8_t px = cx, py = cy, d = path[k] & 7;
		cx = (uint8_t)(cx + wdx[d]); cy = (uint8_t)(cy + wdy[d]);
		p[0] = (int16_t)cx * 16 + 8; p[1] = (int16_t)cy * 16 + 8; p[2] = (int16_t)z * 24 + 16;
		p[3] = (int16_t)lx * 16 + 8; p[4] = (int16_t)ly * 16 + 8; p[5] = p[2];
		s.hit = 0xFF;
		int8_t r = fire_line(p, 1, l);
		uint8_t wx = 0xFF, wy = 0;
		if (r > V_EMPTY && r < V_UNIT) { wx = px; wy = py; }
		else if (r == V_UNIT && tgt < n && f[tgt].x == cx && f[tgt].y == cy && f[tgt].z == z) { wx = cx; wy = cy; }
		if (wx == 0xFF) continue;
		out[nw * 3] = wx; out[nw * 3 + 1] = wy; out[nw * 3 + 2] = z;
		nw++;
		lx = wx; ly = wy;
	}
	// последняя точка не в цели — пуска нет (BA_RETHINK :1750-1753)
	if (!nw || tgt >= n || lx != f[tgt].x || ly != f[tgt].y || z != f[tgt].z) return 0;
	return nw;
}

static uint8_t foe(const vu_t *v, uint8_t i, uint8_t intel)
{
	return (v[i].flags & VU_ALIVE) && far_byte(TSS_FAR + i) <= intel
		&& far_byte(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, faction)) != FACTION_HOSTILE
		&& !ai_in_danger(v[i].x, v[i].y, v[i].z);
}

// explosiveEfficacy (:1522-1614) для цели tg — как bai.c gren: отчаяние + сложность/2, +1 за известного врага в радиусе,
// −2 за своего, −4 за себя; врагов меньше двух — только в отчаянии
static uint8_t eff(const aictx_t *c, const unit_t *u, const vu_t *v, uint8_t a, uint8_t tg, uint8_t intel, int16_t rad)
{
	int8_t desp = (int8_t)((100 - u->mor) / 10);
	if (u->hp_max - u->hp > u->hp_max / 3 * 2) desp += 3;
	int8_t e = (int8_t)(desp + ST->difficulty / 2 + !ai_in_danger(v[tg].x, v[tg].y, v[tg].z)), en = 1;   // цель — вне опасной зоны (:1565)
	for (uint8_t i = 0; i < c->n; i++) {
		if (i == tg || !(v[i].flags & VU_ALIVE) || v[i].z != v[tg].z || ai_in_danger(v[i].x, v[i].y, v[i].z)) continue;
		int16_t dx = (int16_t)v[i].x - v[tg].x, dy = (int16_t)v[i].y - v[tg].y;
		if ((uint16_t)(dx * dx + dy * dy) > (uint16_t)(rad * rad)) continue;
		if (i == a) { e -= 4; continue; }
		if (!foe(v, i, 255)) e -= 2;
		else if (far_byte(TSS_FAR + i) <= intel) { en++; e++; }
	}
	return !((desp < 6 && en < 2) || (e <= 0 && en < 10));
}

// wayPointAction (:1674-1755): точки — у оружия или снаряда (-1 — 6 + 2 · сложность; у нас не больше 9, bproj.c
// WP_CAP); цель — первый известный враг вне опасной зоны с путём к нему и выгодным взрывом (радиус — мощность
// снаряда / 20 + 1), точки — по этому пути. Первая годная цель не дала точек в неё — пуска нет (BA_RETHINK)
static uint8_t wp_ai(const aictx_t *c, const unit_t *u, const vu_t *v, uint8_t a, uint8_t intel, const bitem_t *b,
		     const r_items_t *w, uint8_t cost, uint8_t *pt)
{
	rtab_t t;
	r_items_t am;
	uint8_t maxw = w->waypoints;
	uint16_t power = w->power;
	if (b->ammo != 0xFFFF && rtab_open(RES_RULE_ITEMS, &t) && b->ammo < t.n) {
		rtab_get(&t, b->ammo, &am);
		if (!maxw) maxw = am.waypoints;
		power = am.power;
	}
	if (!maxw || u->tu < cost) return 0;
	if (maxw == 0xFF) maxw = (uint8_t)(6 + ST->difficulty * 2);
	if (maxw > 9) maxw = 9;
	for (uint8_t i = 0; i < c->n; i++) {
		if (!foe(v, i, intel)) continue;
		pf_req_t r;
		r.cells = c->cells; r.sx = c->sx; r.sy = c->sy; r.z = u->z; r.sz = c->sz;
		r.fx = u->x; r.fy = u->y; r.tx = v[i].x; r.ty = v[i].y;
		r.budget = 255; r.step = 4; r.page = c->page;
		uint8_t path[PATH_N], np = pf_find(&r, path, PATH_N);
		if (!np || !eff(c, u, v, a, i, intel, (int16_t)(power / 20 + 1))) continue;
		bashot_t q;
		q.page = c->page; q.cells = c->cells; q.sx = c->sx; q.sy = c->sy; q.sz = c->sz;
		q.shooter = a; q.n = c->n;
		return wp_plan(&q, i, path, np, maxw, pt);
	}
	return 0;
}

static void wp_fire(const aictx_t *c, uint8_t a, uint8_t right, const bitem_t *b, const r_items_t *w, uint8_t cost,
		    const uint8_t *pt, uint8_t nw)
{
	for (uint8_t k = 0; k < 3; k++) {                // bproj.c wp_x[9], wp_y[9], wp_z[9] — память банка 42 с #BF00
		uint8_t col[9];
		for (uint8_t j = 0; j < nw; j++) col[j] = pt[j * 3 + k];
		far_write(FAR(BANK42_PAGE, 0x3F00 + k * 9), col, nw);
	}
	far_t ua = UNITS_FAR + (uint16_t)a * sizeof(unit_t) + offsetof(unit_t, tu);
	uint8_t tu = (uint8_t)(far_byte(ua) - cost);
	far_write(ua, &tu, 1);
	if (w->compatible_ammo.n) bi_spend(c->page, a, right);
	bashot_t q;
	q.page = c->page; q.cells = c->cells; q.sx = c->sx; q.sy = c->sy; q.sz = c->sz;
	q.shooter = a; q.n = c->n; q.tx = pt[0]; q.ty = pt[1]; q.tz = pt[2];
	q.action = BA_LAUNCH; q.acc = 0; q.weapon = b->item; q.ammo = b->ammo;
	bp_wpn = nw;
	bp_launch(&q);
	bp_wpn = 0;
}

// Ход ракетницей (bai.c launch_ai): точек нет — 0; не повёрнут (aim = 0) — 1 + направление к первой точке; повёрнут —
// пуск, 9
uint8_t wp_go(const wpgo_t *g) __banked
{
	uint8_t pt[27], nw = wp_ai(g->c, g->u, g->v, g->a, g->intel, g->b, g->w, g->cost, pt);
	if (!nw) return 0;
	if (!g->aim) return (uint8_t)(1 + dir_to((int16_t)pt[0] - g->u->x, (int16_t)pt[1] - g->u->y));
	wp_fire(g->c, g->a, g->right, g->b, g->w, g->cost, pt, nw);
	return 9;
}

static uint8_t is_alien(uint8_t i)
{
	return far_byte(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, faction)) == FACTION_HOSTILE;
}

// getNodeOfBestEfficacy (:2108-2160): узлы (не пустышки) в 20 клетках от бросающего и дальше радиуса взрыва;
// очки — +1 за известного врага ближе радиуса к узлу, −2 за своего (и за себя); лучший — с очками больше 2.
// Расстояние — ceil(sqrt(dx² + dy²)) по x, y (TileEngine::distance), видимость узла — тот же этаж. 1 — нашёл (xy)
static uint8_t best_node(const wpgo_t *g, int16_t rad, uint8_t *xy)
{
	const unit_t *u = g->u;
	const vu_t *v = g->v;
	far_t np;
	uint16_t nn = mapgen_nodes(&np);
	int8_t best = 2;
	uint16_t r2 = (uint16_t)(rad * rad), in2 = rad > 0 ? (uint16_t)((rad - 1) * (rad - 1)) : 0;
	for (uint16_t k = 0; k < nn; k++) {
		bnode_t b;
		far_read(np + (uint32_t)k * sizeof b, &b, sizeof b);
		if (b.x == 0xFF || b.z != u->z) continue;
		int16_t dx = (int16_t)b.x - u->x, dy = (int16_t)b.y - u->y;
		uint16_t d2 = (uint16_t)(dx * dx + dy * dy);
		if (d2 > 400 || d2 <= r2) continue;          // дальше 20 или в радиусе от себя
		int8_t pts = 0;
		for (uint8_t i = 0; i < g->c->n; i++) {
			if (!(v[i].flags & VU_ALIVE) || v[i].z != b.z || ai_in_danger(v[i].x, v[i].y, v[i].z)) continue;
			dx = (int16_t)v[i].x - b.x; dy = (int16_t)v[i].y - b.y;
			if (rad <= 0 || (uint16_t)(dx * dx + dy * dy) > in2) continue;   // distance < radius
			if (i == g->a || is_alien(i)) pts -= 2;
			else if (far_byte(TSS_FAR + i) <= g->intel) pts++;
		}
		if (pts > best) { best = pts; xy[0] = b.x; xy[1] = b.y; }
	}
	return best > 2;
}

// Граната (AIModule::grenadeAction :1839-1874): с хода 3 (turnAIUseGrenade), времени хватает (4 — достать, взвод
// 50 % и бросок 25 % времени), взрыв у цели выгоден (eff), иначе — узел лучшей выгоды. Бросок — сразу взведённой
// (bact.c throw_it), взрыв — в конце хода; упала — опасная зона до конца хода (ProjectileFlyBState.cpp:527-532;
// точка — цель броска, не место падения) — bai.c ai_dz
uint8_t wp_gren(const wpgo_t *g, uint8_t tg) __banked
{
	const aictx_t *c = g->c;
	const unit_t *u = g->u;
	const vu_t *v = g->v;
	if (c->turn < 3) return 0;
	uint8_t cost = (uint8_t)(4 + (uint16_t)u->tu_max * 75 / 100);
	if (u->tu < cost) return 0;
	uint16_t gi = bi_grenade(c->page, g->a, 0);
	rtab_t t;
	r_items_t w;
	if (gi == 0xFFFF || !rtab_open(RES_RULE_ITEMS, &t) || gi >= t.n) return 0;
	rtab_get(&t, gi, &w);
	int16_t rad = w.blast_radius;
	if (rad < 0) rad = w.damage_type == 2 ? w.power / 30 + 1 : (w.damage_type == 3 || w.damage_type == 6 || w.damage_type == 9) ? w.power / 20 : 0;
	if (rad > 11) rad = 11;
	uint8_t tx = v[tg].x, ty = v[tg].y, tz = v[tg].z;
	if (!eff(c, u, v, g->a, tg, g->intel, rad)) {   // у цели невыгодно — узел лучшей выгоды
		uint8_t xy[2];
		if (!best_node(g, rad, xy)) return 0;
		tx = xy[0]; ty = xy[1]; tz = u->z;
	}
	uint8_t hand;
	if (bi_grenade(c->page, g->a, &hand) == 0xFFFF) return 0;
	bi_hands(c->page, c->n);
	bafire_t q;
	q.s.page = c->page; q.s.cells = c->cells; q.s.sx = c->sx; q.s.sy = c->sy; q.s.sz = c->sz;
	q.s.shooter = g->a; q.s.n = c->n; q.s.tx = tx; q.s.ty = ty; q.s.tz = tz;
	q.s.action = BA_THROW; q.s.acc = u->throwing;
	q.hand = hand; q.tu = cost;
	if (ba_fire(&q)) return 0;                       // далеко или некуда (validateThrow)
	uint8_t dz[4] = { tx, ty, tz, (uint8_t)(rad > 0 ? rad : 1) };
	far_write(FAR(0xED, 0x3FFC), dz, 4);            // bai.c ai_dz
	return 1;
}
