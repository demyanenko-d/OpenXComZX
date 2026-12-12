// Укрытия, засады и точки выстрела ИИ (банк 19): оценка клеток для bthink.c (банк 16 — места нет) —
// AIModule::setupEscape (:788-981), setupAmbush (:588-699) и findFirePoint (:1446-1520),
// REF/OpenXcom/src/Battlescape/AIModule.cpp.
// Клетки оцениваются по таблицам одной волны поиска пути вокруг юнита (окно ±10 —
// Pathfinding::findReachable, pf_reach_cost); обзор клетки (getSpottingUnits) — линии взгляда
// известных бойцов, и только для клеток, которые ещё могут обойти лучшую по очкам (итог тот же,
// что у полного перебора). Упрощения — в шапке bthink.c.
#include <stdint.h>
#include <stddef.h>
#include "far.h"
#include "game.h"
#include "units.h"
#include "vision.h"
#include "pathfind.h"
#include "mapgen.h"
#include "doors.h"
#include "bai.h"
#include "bthink.h"
#include "bsmoke.h"

#define AMB_MAX   24                      // узлов-кандидатов засады
#define NONE      (-32000)                // «оценки нет» (-100000 оригинала)

static const int8_t ddx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const int8_t ddy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };

// TileEngine::distance: корень вверх
static uint8_t dist(int16_t dx, int16_t dy)
{
	uint16_t v = (uint16_t)(dx * dx + dy * dy), r = 0;
	for (uint16_t b = 0x80; b; b >>= 1) if ((r | b) * (r | b) <= v) r |= b;
	if (r * r < v) r++;
	return (uint8_t)r;
}

// Сколько известных бойцов X-COM видят юнит, стой он в (x, y, z) (getSpottingUnits :1009-1040:
// в 20 клетках и на линии взгляда)
static uint8_t spotters(th_t *t, uint8_t x, uint8_t y, uint8_t z)
{
	vu_t *me = &t->v[t->a];
	uint8_t ox = me->x, oy = me->y, oz = me->z, n = 0;
	me->x = x; me->y = y; me->z = z;
	for (uint8_t i = 0; i < t->c->n; i++)
		if ((t->kn[i] & K_XCOM) && vis_pair(t->v, t->c->n, i, t->a, 0)) n++;
	me->x = ox; me->y = oy; me->z = oz;
	return n;
}

// Волна поиска пути вокруг юнита на всё его время (findReachable): по её таблицам — цена клеток
static void reach(th_t *t)
{
	if (t->wave) return;
	const aictx_t *c = t->c;
	pf_req_t r;
	r.cells = c->cells; r.sx = c->sx; r.sy = c->sy; r.z = t->u.z; r.sz = c->sz;
	r.fx = r.tx = t->u.x; r.fy = r.ty = t->u.y;
	r.budget = t->u.tu; r.step = TH_STEP; r.page = c->page;
	pf_near_once();
	pf_margin_once(TH_WIN);
	pf_find(&r, 0, 0);
	t->wave = 1;
}

// Клетка занята живым юнитом (кроме самого)
static uint8_t taken(const th_t *t, uint8_t x, uint8_t y, uint8_t z)
{
	for (uint8_t i = 0; i < t->c->n; i++) {
		const vu_t *o = &t->v[i];
		if (i != t->a && (o->flags & VU_ALIVE) && o->x == x && o->y == y && o->z == z) return 1;
	}
	return 0;
}

// Бегство (setupEscape :788-981): 121 клетка квадрата 11x11 вокруг в случайном порядке, затем до
// 29 случайных в ±10 и этаж ±1 «отчаянно»; оценка — 100 (110), +15 своей клетке, если её не видят,
// ±10 за каждого видящего меньше/больше, чем сейчас (−10 сверху, если видят не меньше), и
// расстояние до цели: в оригинале (:886-893) обе ветви дают +10 · |изменение| — и ближе тоже.
// Клетка — достижимая за время юнита; хватает оценки выше 100 — дальше не ищет
uint8_t cv_escape(th_t *t, uint8_t *xy) __banked
{
	const unit_t *u = &t->u;
	reach(t);
	uint8_t ag = t->c->n, d0 = 0;            // цель — ближайшая видимая (selectNearestTarget :794)
	for (uint8_t i = 0; i < t->c->n; i++)
		if ((t->kn[i] & K_KNOWN) && vis_pair(t->v, t->c->n, t->a, i, 0)) {
			uint8_t d = dist((int16_t)t->v[i].x - u->x, (int16_t)t->v[i].y - u->y);
			if (ag == t->c->n || d < d0) { ag = i; d0 = d; }
		}
	uint8_t idx = (uint8_t)rng_range(0, 120), st = (uint8_t)rng_range(0, 109);
	st = (uint8_t)(st + 1 + st / 10);        // 1..120 без кратных 11: обход всех 121 клеток
	int16_t best = NONE;
	uint8_t bx = 0, by = 0;
	for (uint8_t k = 0; k < 150 && best <= 100; k++) {
		int16_t x = u->x, y = u->y, s;
		uint8_t z = u->z;
		if (k < 121) {
			x += (int16_t)(idx % 11) - 5; y += (int16_t)(idx / 11) - 5;
			idx += st; if (idx >= 121) idx -= 121;
			s = 100;
			if (x == u->x && y == u->y) {
				if (t->spot) { x += (int16_t)rng_range(0, 40) - 20; y += (int16_t)rng_range(0, 40) - 20; }
				else s += 15;
			}
		} else {
			s = 110;                          // ruuuuuuun
			x += (int16_t)rng_range(0, 20) - 10; y += (int16_t)rng_range(0, 20) - 10;
			int16_t nz = (int16_t)z + (int16_t)rng_range(0, 2) - 1;
			if (nz < 0) nz = 0;
			if (nz < t->c->sz) z = (uint8_t)nz;
		}
		if (x < 0 || y < 0 || x >= t->c->sx || y >= t->c->sy) continue;   // за край карты — нет
		if (ag < t->c->n) {
			uint8_t df = dist(x - t->v[ag].x, y - t->v[ag].y);
			s += (int16_t)(df > d0 ? df - d0 : d0 - df) * 10;
		}
		if (pf_reach_cost((uint8_t)x, (uint8_t)y, z) == 0xFF || taken(t, (uint8_t)x, (uint8_t)y, z)) continue;
		if (s + (int16_t)t->spot * 10 <= best) continue;   // лучше не станет — без линий взгляда
		uint8_t sp = spotters(t, (uint8_t)x, (uint8_t)y, z), me = t->spot;
		if (me || sp) s += me <= sp ? -(int16_t)(1 + sp - me) * 10 : (int16_t)(me - sp) * 10;   // EXPOSURE_PENALTY
		if (s > best && fs_count() && fs_fire_at((uint8_t)x, (uint8_t)y, z)) s -= 40;   // FIRE_PENALTY (:918)
		if (s > best && ai_in_danger((uint8_t)x, (uint8_t)y, z)) s -= 100;   // getDangerous: BASE_SYSTEMATIC_SUCCESS (:920)
		if (s > best) { best = s; bx = (uint8_t)x; by = (uint8_t)y; }
	}
	if (best == NONE) return 0;
	xy[0] = bx; xy[1] = by;
	return 1;
}

// Сектор обзора юнита v (BattleUnit::checkViewSector): клетка (x, y) в нём
static uint8_t in_sector(const vu_t *v, uint8_t x, uint8_t y)
{
	int16_t dx = (int16_t)x - v->x, dy = (int16_t)v->y - y;
	switch (v->dir & 7) {
	case 0: return dx + dy >= 0 && dy - dx >= 0;
	case 1: return dx >= 0 && dy >= 0;
	case 2: return dx + dy >= 0 && dy - dx <= 0;
	case 3: return dy <= 0 && dx >= 0;
	case 4: return dx + dy <= 0 && dy - dx <= 0;
	case 5: return dx <= 0 && dy <= 0;
	case 6: return dx + dy <= 0 && dy - dx >= 0;
	default: return dy >= 0 && dx <= 0;
	}
}

// Ближайший известный боец X-COM (selectClosestKnownEnemy :1101-1118); #FF — нет
static uint8_t closest(const th_t *t)
{
	uint8_t e = 0xFF, md = 255;
	for (uint8_t i = 0; i < t->c->n; i++)
		if (t->kn[i] & K_XCOM) {
			uint8_t d = dist((int16_t)t->v[i].x - t->u.x, (int16_t)t->v[i].y - t->u.y);
			if (d < md) { md = d; e = i; }
		}
	return e;
}

// Точка выстрела (findFirePoint :1446-1520): цель — ближайший известный боец; 121 клетка квадрата
// 11x11 на своём этаже в случайном порядке, достижимые с запасом на выстрел навскидку, откуда цель
// видна (canTargetUnit — у нас линия взгляда без сектора, vis_pair); очки — 100 − 10 за каждого
// видящего клетку бойца + время, что останется после пути, +10 вне сектора цели; больше 125 —
// сразу, иначе лучшая выше 70. Своя клетка не годится (путь пуст — getStartDirection −1).
// Линии взгляда — только для клеток, которые ещё могут обойти лучшую. res: x, y, лицом к цели;
// при неудаче (для сценариев) — достижимых клеток, откуда цель видна, лучшие очки (#FF — цели нет)
uint8_t cv_fire(th_t *t, uint8_t snap, uint8_t *res) __banked
{
	const unit_t *u = &t->u;
	uint8_t e = closest(t), nr = 0, nv = 0;
	res[0] = res[1] = res[2] = 0xFF;
	if (e == 0xFF) return 0;
	reach(t);
	uint8_t lim = u->tu > snap ? (uint8_t)(u->tu - snap) : 0, tu = u->tu, z = u->z;
	uint8_t idx = (uint8_t)rng_range(0, 120), st = (uint8_t)rng_range(0, 109);
	st = (uint8_t)(st + 1 + st / 10);        // RNG::shuffle — шаг, взаимно простой с 121
	vu_t *me = &t->v[t->a], *ev = &t->v[e];
	uint8_t mx = me->x, my = me->y;
	int16_t best = 0;
	for (uint8_t k = 0; k < 121 && best <= 125; k++) {
		int16_t x = (int16_t)u->x + (int16_t)(idx % 11) - 5, y = (int16_t)u->y + (int16_t)(idx / 11) - 5;
		idx += st; if (idx >= 121) idx -= 121;
		if (x < 0 || y < 0 || x >= t->c->sx || y >= t->c->sy || (x == mx && y == my)) continue;
		uint8_t cost = pf_reach_cost((uint8_t)x, (uint8_t)y, z);
		if (cost == 0xFF || cost > lim) continue;
		nr++;
		int16_t s = 100 + (int16_t)(tu - cost);
		if (!in_sector(ev, (uint8_t)x, (uint8_t)y)) s += 10;
		if (s <= best || taken(t, (uint8_t)x, (uint8_t)y, z)) continue;   // лучше не станет — без линий
		me->x = (uint8_t)x; me->y = (uint8_t)y;
		uint8_t ok = vis_pair(t->v, t->c->n, t->a, e, 0);
		me->x = mx; me->y = my;
		if (!ok) continue;
		nv++;
		s -= (int16_t)spotters(t, (uint8_t)x, (uint8_t)y, z) * 10;
		if (s > best) {
			best = s;
			res[0] = (uint8_t)x; res[1] = (uint8_t)y;
			res[2] = dir_to((int16_t)ev->x - x, (int16_t)ev->y - y);
		}
	}
	if (best > 70) return 1;
	res[0] = nr; res[1] = nv; res[2] = (uint8_t)best;
	return 0;
}

// Окно рядом (TileEngine::faceWindow): стена клетки или соседа с её стороны есть и не держит обзор
static uint8_t window_at(const aictx_t *c, uint8_t x, uint8_t y, uint8_t z)
{
	for (uint8_t k = 0; k < 4; k++) {        // своя северная, западная восточного, северная южного, своя западная
		uint8_t cx = (uint8_t)(x + (k == 1)), cy = (uint8_t)(y + (k == 2)), cl[4];
		if (cx >= c->sx || cy >= c->sy) continue;
		far_read(c->cells + ((uint32_t)(((uint16_t)z * c->sy + cy) * c->sx + cx) << 2), cl, 4);
		uint8_t p = cl[(k & 1) ? 1 : 2];
		if (p && !(far_byte(FAR(c->page, PF_FLAGS) + p) & 2)) return 1;
	}
	return 0;
}

// Засада (setupAmbush :588-699): цель — ближайший известный боец; узлы маршрутов в 10 клетках на
// своём этаже, достижимые с запасом на выстрел навскидку, где цель и бойцы юнит не видят, а цель
// до узла дойдёт; очки — 100 минус время пути, +25 у окна; первый лучший выше 80 — сразу. Лицом —
// туда, где пришелец первым увидит цель, идущую к узлу (:664-687)
uint8_t cv_ambush(th_t *t, uint8_t snap, uint8_t *res) __banked
{
	res[0] = res[1] = res[2] = 0;             // неудача — для сценариев: кандидатов, дойдёт враг, их видят
	const aictx_t *c = t->c;
	const unit_t *u = &t->u;
	if (!t->known) return 0;
	uint8_t e = closest(t);
	if (e == 0xFF) return 0;
	reach(t);
	uint8_t cx[AMB_MAX], cy[AMB_MAX], cc[AMB_MAX], nc = 0;
	far_t np;
	uint16_t nn = mapgen_nodes(&np);
	uint8_t lim = u->tu > snap ? (uint8_t)(u->tu - snap) : 0;
	for (uint16_t k = 0; k < nn && nc < AMB_MAX; k++) {
		uint8_t b[3];
		far_read(np + (uint32_t)k * sizeof(bnode_t), b, 3);
		if (b[0] == 0xFF || b[2] != u->z) continue;               // пустышка, другой этаж
		int16_t dx = (int16_t)b[0] - u->x, dy = (int16_t)b[1] - u->y;
		if ((uint16_t)(dx * dx + dy * dy) > 100) continue;        // distance > 10
		uint8_t cost = pf_reach_cost(b[0], b[1], b[2]);
		if (cost > lim) continue;                                 // и #FF — не дойти
		cx[nc] = b[0]; cy[nc] = b[1]; cc[nc++] = cost;
	}
	res[0] = nc;
	if (!nc) return 0;
	// Волна от цели: дойдёт ли она до узлов (окно — вокруг неё и юнита с запасом 10)
	pf_req_t r;
	vu_t *ev = &t->v[e];
	r.cells = c->cells; r.sx = c->sx; r.sy = c->sy; r.z = ev->z; r.sz = c->sz;
	r.fx = ev->x; r.fy = ev->y; r.tx = u->x; r.ty = u->y;
	r.budget = 255; r.step = TH_STEP; r.page = c->page;
	pf_near_once();
	pf_margin_once(TH_WIN);
	pf_find(&r, 0, 0);
	t->wave = 0;
	int16_t best = 0;
	uint8_t bj = 0xFF;
	for (uint8_t j = 0; j < nc && best <= 80; j++) {
		int16_t s = 100 - (int16_t)cc[j];
		if (window_at(c, cx[j], cy[j], u->z)) s += 25;            // COVER_BONUS
		if (s <= best) continue;
		if (pf_reach_cost(cx[j], cy[j], u->z) == 0xFF) continue;
		res[1]++;
		if (taken(t, cx[j], cy[j], u->z) && (cx[j] != u->x || cy[j] != u->y)) continue;
		if (spotters(t, cx[j], cy[j], u->z)) { res[2]++; continue; }
		best = s; bj = j;
	}
	if (bj == 0xFF) return 0;
	uint8_t ax = cx[bj], ay = cy[bj];
	res[0] = ax; res[1] = ay; res[2] = 0xFF;
	// Цель мысленно идёт к узлу (её путь — из той же волны): первая клетка, где юнит с узла её
	// видит, задаёт разворот
	uint8_t path[48];
	uint8_t n = pf_back(ax, ay, path, sizeof path);
	vu_t *me = &t->v[t->a];
	uint8_t mx = me->x, my = me->y, ex = ev->x, ey = ev->y;
	me->x = ax; me->y = ay;
	for (uint8_t k = 0; k < n; k++) {
		ev->x = (uint8_t)(ev->x + ddx[path[k]]); ev->y = (uint8_t)(ev->y + ddy[path[k]]);
		if (vis_pair(t->v, t->c->n, t->a, e, 0)) { res[2] = dir_to((int16_t)ev->x - ax, (int16_t)ev->y - ay); break; }
	}
	me->x = mx; me->y = my; ev->x = ex; ev->y = ey;
	return 1;
}

