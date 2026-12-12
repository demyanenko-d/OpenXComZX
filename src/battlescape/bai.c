// Ход пришельцев (банк 36): упрощённый AIModule оригинала (REF/OpenXcom/src/Battlescape/
// AIModule.cpp). Пришельцы ходят по очереди, по такту экрана боя:
//   - видит бойца X-COM (getVisibleUnits — тот же обзор, что у отряда, vision.c) и в руке
//     заряженное оружие — поворачивается и стреляет; способ — selectFireMethod (:1775-1834:
//     ближе 4 клеток — очередь, дальше 12 — прицельный, иначе навскидку, по времени), меткость —
//     getFiringAccuracy (firing · точность оружия, с колена · 1.15, двуручное при занятой второй
//     руке · 0.8), до трёх атак за ход;
//   - режим — патруль, засада, бой или бегство (AIModule::think, evaluateAIMode) — выбирает
//     bthink.c (банк 16); там же путь патруля (setupPatrol), укрытия (setupEscape) и засады
//     (setupAmbush). Здесь — бой и исполнение пути: на виду у отряда — шагами с анимацией
//     (bwalk.c), вне вида — сразу по клетке; после каждого шага экран пересчитывает обзор отряда
//     (AI_SEE). Новая цель на пути обрывает его (UnitWalkBState:253), кроме бегства и разбега к
//     цели ближнего боя; путь засады и бегства — последнее действие юнита, в конце — разворот;
//   - перед действием, после шага и выстрела пришелец, которого отряд не видит, снова невидим
//     (handleAI:204, UnitWalkBState.cpp:197-201) — стирается с карты, дальше «Hidden Movement».
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "loader.h"
#include "units.h"
#include "bitems.h"
#include "bmenu.h"
#include "bview.h"
#include "vision.h"
#include "pathfind.h"
#include "doors.h"
#include "mapgen.h"
#include "bact.h"
#include "bai.h"
#include "bspawn.h"
#include "bsmoke.h"
#include "bproj.h"
#include "bescape.h"
#include "bpsi.h"
#include "bthink.h"
#include "breact.h"
#include "bwaypt.h"

#define STEP_TU   4
#define PATH_MAX  48
#define ATK_MAX   3

// Память банка (tools/build.ps1 ram = #BF00): код — до #BEFF
static uint8_t __at(0xBF00) ai_path[PATH_MAX];
static uint8_t __at(0xBF30) ai_a;        // кто ходит
static uint8_t __at(0xBF31) ai_pn;       // шагов в пути
static uint8_t __at(0xBF32) ai_pi;       //   и пройдено
static uint8_t __at(0xBF33) ai_moved;    // уже шёл в этот ход
static uint8_t __at(0xBF34) ai_atk;      // атак в этот ход
static uint8_t __at(0xBF35) ai_walk;     // идёт шаг с анимацией
static uint8_t __at(0xBF36) ai_wx;       // куда шаг
static uint8_t __at(0xBF37) ai_wy;
static uint8_t __at(0xBF38) ai_aim;      // повернулся к цели — выстрел в следующем такте (карта видна)
static uint8_t __at(0xBF39) ai_door;     // едут створки НЛО, открытые пришельцем (doors_anim)
static uint8_t __at(0xBF3A) ai_dtm;      //   кадр (frames), когда сменили их кадр
// Сценарии: путь патруля задан извне — ED:3F3B число шагов (до 4), ED:3F3C.. направления; берётся
// вместо случайного узла первым же патрулём (tests/bat_aidoor.oxs) и сбрасывается
static uint8_t __at(0xBF3B) ai_dbgn;
static uint8_t __at(0xBFF4) ai_mcp;      // второй проход хода: бойцы под контролем пришельцев
static uint8_t __at(0xBFF5) ai_fl;       // как идти по пути (bthink.h TH_FINAL, TH_HIDE, TH_DESP)
static uint8_t __at(0xBFF6) ai_face;     //   и куда повернуться в конце (#FF — никуда)
static uint8_t __at(0xBFF7) ai_nvis;     // видимых врагов при решении: стало больше — путь обрывается
static uint8_t __at(0xBFF8) ai_mt;       // цель удара (#FF — нет): повернулся — удар в следующем такте, и
                                         //   снова, пока есть время (MeleeAttackBState::think)
static uint8_t __at(0xBFF9) ai_chg;      // разбег к цели (#FF — нет): в конце пути — удар (postPathProcedures)
static uint8_t __at(0xBFFC) ai_dz[4];    // опасная зона хода (TileEngine::setDangerZone): x, y, z, радиус (0 — нет)
static uint8_t __at(0xBFFB) ai_res;      // резерв времени на этом пути (патруль с огнестрельным, think :320-333)
static uint8_t __at(0xBFFA) ai_mor;      // выбор оружия на решение (selectMeleeOrRanged): 0 — не выбирали,
                                         //   1 — огнестрельное, 2 — ближнего боя
#define AI_DBGP ((uint8_t *)0xBF3C)
extern volatile uint16_t frames;         // crt0.s
// #BF40..#BF67 — ai_tss[MAX_BUNITS], turnsSinceSpotted (bai.h)
#define CHEAT_TURN 20                     // AlienDeployment::_cheatTurn по умолчанию

static const int8_t dir_dx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const int8_t dir_dy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };

static void u_get(uint8_t i, unit_t *u) { far_read(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u); }
static void u_set(uint8_t i, const unit_t *u) { far_write(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u); }

// Видимый пришелец перешёл в клетку: камера на него, если он за краем экрана, и на его этаж
// (UnitWalkBState.cpp:169-172)
static void follow(const unit_t *u)
{
	if (!u->seen) return;
	if (!bv_on_screen(u->x, u->y, u->z, u->size > 1)) bv_center(u->x, u->y);
	if (u->z != bv_level()) bv_set_level(u->z, 0);
}

static uint16_t isqrt(uint16_t v)
{
	uint16_t r = 0;
	for (uint16_t b = 0x80; b; b >>= 1) if ((r | b) * (r | b) <= v) r |= b;
	return r;
}

static void fill_vu(const aictx_t *c, vu_t *v);

// Юнит i — пришелец (живость — в vu_t)
static uint8_t hostile(uint8_t i)
{
	return far_byte(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, faction)) == FACTION_HOSTILE;
}

// Обзор пришельца a (calculateFOV): всех не-пришельцев в его секторе — «видели только что»
static void spot_by(const aictx_t *c, vu_t *v, uint8_t a)
{
	if (!(v[a].flags & VU_ALIVE) || !hostile(a)) return;
	for (uint8_t i = 0; i < c->n; i++)
		if ((v[i].flags & VU_ALIVE) && ai_tss[i] && !hostile(i) && vis_pair(v, c->n, a, i, 1)) ai_tss[i] = 0;
}

static void spot_all(const aictx_t *c)
{
	vu_t v[MAX_BUNITS];
	fill_vu(c, v);
	for (uint8_t a = c->nsold; a < c->n; a++) spot_by(c, v, a);
}

// Пришелец сменил клетку (UnitWalkBState.cpp:201 — calculateFOV): кого он теперь видит
static void moved(const aictx_t *c)
{
	vu_t v[MAX_BUNITS];
	fill_vu(c, v);
	spot_by(c, v, ai_a);
}

// Кого каждый боец уже видел в этот ход (BattleUnit::_unitsSpottedThisTurn): по биту на юнита
#define AI_SPOT ((uint8_t *)0xBF68)      // MAX_UNITS x 5 байт, до #BFA3
#define SPOT_W  ((MAX_BUNITS + 7) / 8)

uint8_t ai_spotted(uint8_t s, const uint8_t *list, uint8_t n) __banked
{
	uint8_t r = 0;
	if (s >= MAX_UNITS) return 0;
	uint8_t *m = AI_SPOT + (uint16_t)s * SPOT_W;
	for (uint8_t k = 0; k < n; k++) {
		uint8_t i = list[k], b = (uint8_t)(1 << (i & 7));
		if (!(m[i >> 3] & b)) { m[i >> 3] |= b; r = 1; }
	}
	return r;
}

// Начало хода X-COM (prepareNewTurn + recalculateFOV): у бойцов в списке — кого они видят сейчас
static void spot_reset(const aictx_t *c)
{
	vu_t v[MAX_BUNITS];
	uint8_t list[16];
	memset(AI_SPOT, 0, MAX_UNITS * SPOT_W);
	fill_vu(c, v);
	for (uint8_t s = 0; s < c->n && s < MAX_UNITS; s++)   // свои (захваченные пришельцы — за MAX_UNITS: без учёта)
		if (v[s].dir & VU_XD) ai_spotted(s, list, vis_list(v, c->n, s, list, sizeof list));
}

void ai_tss_init(const aictx_t *c) __banked
{
	memset(ai_tss, 255, MAX_BUNITS);
	memset(ai_hitby, 0, MAX_BUNITS * 2);
	ai_dbgn = 0;
	ai_think_init();
	sp_reset();                                      // заражённых нет (bspawn.c)
	fs_reset(c->page);                               // ничего не горит (bsmoke.c)
	for (uint8_t i = c->nsold; i < c->n; i++) {      // целей патруля ещё нет (dset/ilevel — снаряжению)
		unit_t x;
		u_get(i, &x);
		U_TONODE(&x) = 0xFFFF;
		u_set(i, &x);
	}
	spot_reset(c);
}

void ai_round(const aictx_t *c, uint8_t turn) __banked
{
	uint8_t live = 0;
	unit_t x;
	for (uint8_t i = c->nsold; i < c->n; i++) { u_get(i, &x); if (x.alive && x.faction == FACTION_HOSTILE) live++; }
	uint8_t cheat = turn > CHEAT_TURN || (turn > CHEAT_TURN / 2 && live <= 2);
	for (uint8_t i = 0; i < c->n; i++) {
		if (ai_tss[i] < 255) ai_tss[i]++;
		if (cheat && i < c->nsold) { u_get(i, &x); if (x.alive) ai_tss[i] = 0; }
	}
	spot_all(c);
	spot_reset(c);
	memset(ai_hitby, 0, MAX_BUNITS * 2);             // AIModule::reset — пришельцы забывают, кто в них попал
}

void ai_spot(const aictx_t *c, uint8_t m) __banked
{
	vu_t v[MAX_BUNITS];
	if (!ai_tss[m]) return;
	fill_vu(c, v);
	for (uint8_t a = c->nsold; a < c->n && ai_tss[m]; a++)
		if ((v[a].flags & VU_ALIVE) && hostile(a) && vis_pair(v, c->n, a, m, 1)) ai_tss[m] = 0;
}

void ai_start(const aictx_t *c) __banked
{
	spot_all(c);                                     // recalculateFOV в endTurn
	ai_a = 0;
	ai_mcp = 0;
	ai_pn = ai_pi = ai_moved = ai_atk = ai_walk = ai_aim = ai_door = ai_fl = ai_res = 0;
	ai_dz[3] = 0;                                    // опасных клеток нет (prepareNewTurn :1447)
	ai_mt = ai_chg = ai_face = 0xFF;
}

// Следующий пришелец
static void next_alien(void)
{
	ai_a++;
	ai_pn = ai_pi = ai_moved = ai_atk = ai_fl = ai_mor = ai_res = 0;
	ai_mt = ai_chg = ai_face = 0xFF;
}

// Цена действия (getActionTUs): процент от времени юнита, flatRate — как есть
static uint8_t tu_cost(const unit_t *u, const r_items_t *w, uint8_t v)
{
	return (w->flags & ITEMS_F_FLAT_RATE) ? v : (uint8_t)((uint16_t)u->tu_max * v / 100);
}

// Обзор: юниты копией на стеке (vision.c) — bloot.c vis_fill (разбор записей на ассемблере): своё
// чтение записей (48 байт на юнита, по нескольку раз за шаг пришельца) стоило ~4 % хода ИИ
static void fill_vu(const aictx_t *c, vu_t *v)
{
	vis_fill(v, c->n, 0);
}

// Граната (AIModule::grenadeAction, explosiveEfficacy :1522-1614, :1839-1874): с хода 3
// (turnAIUseGrenade), времени хватает (4 — достать, взвод 50 % и бросок 25 % времени), выгода:
// отчаяние (мораль, раны) + сложность/2, по +1 за каждого известного врага в радиусе на том же этаже
// (цель — тоже), по −2 за своего, −4, если сам в радиусе; врагов меньше двух — только в отчаянии.
// Выгоды у цели мало — узел маршрута лучшей выгоды (getNodeOfBestEfficacy, best_node). Упрощено: без трассы от
// взрыва до каждого (canTargetTile) — тот же этаж.
// Бросок — сразу взведённой (bact.c throw_it), взрыв — в конце хода. 1 — бросил
// getNodeOfBestEfficacy (:2108-2160): узлы (не пустышки) в 20 клетках от бросающего и дальше радиуса взрыва;
// очки — +1 за известного врага ближе радиуса к узлу, −2 за своего (и за себя); лучший — с очками больше 2.
// Расстояние — ceil(sqrt(dx² + dy²)) по x, y (TileEngine::distance), видимость узла — тот же этаж. 1 — нашёл (xy)
// Клетка в опасной зоне (Tile::getDangerous): круг радиуса гранаты, брошенной пришельцем в этот ход. У оригинала —
// клетки, до которых от взрыва дотянется линия (calculateLine), у нас без стен
static uint8_t danger(uint8_t x, uint8_t y, uint8_t z)
{
	uint8_t r = ai_dz[3];
	if (!r || z != ai_dz[2]) return 0;
	int16_t dx = (int16_t)x - ai_dz[0], dy = (int16_t)y - ai_dz[1];
	return (uint16_t)(dx * dx + dy * dy) <= (uint16_t)r * r;
}

uint8_t ai_in_danger(uint8_t x, uint8_t y, uint8_t z) __banked
{
	return danger(x, y, z);
}

static uint8_t best_node(const aictx_t *c, const unit_t *u, const vu_t *v, uint8_t intel, int16_t rad, uint8_t *xy)
{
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
		for (uint8_t i = 0; i < c->n; i++) {
			if (!(v[i].flags & VU_ALIVE) || v[i].z != b.z || danger(v[i].x, v[i].y, v[i].z)) continue;
			dx = (int16_t)v[i].x - b.x; dy = (int16_t)v[i].y - b.y;
			if (rad <= 0 || (uint16_t)(dx * dx + dy * dy) > in2) continue;   // distance < radius
			if (i == ai_a || hostile(i)) pts -= 2;
			else if (ai_tss[i] <= intel) pts++;
		}
		if (pts > best) { best = pts; xy[0] = b.x; xy[1] = b.y; }
	}
	return best > 2;
}

static uint8_t gren(const aictx_t *c, unit_t *u, const vu_t *v, uint8_t tg, uint8_t intel)
{
	if (c->turn < 3) return 0;
	uint8_t cost = (uint8_t)(4 + (uint16_t)u->tu_max * 75 / 100);
	if (u->tu < cost) return 0;
	uint16_t gi = bi_grenade(c->page, ai_a, 0);
	rtab_t t;
	r_items_t w;
	if (gi == 0xFFFF || !rtab_open(RES_RULE_ITEMS, &t) || gi >= t.n) return 0;
	rtab_get(&t, gi, &w);
	int16_t rad = w.blast_radius;
	if (rad < 0) rad = w.damage_type == 2 ? w.power / 30 + 1 : (w.damage_type == 3 || w.damage_type == 6 || w.damage_type == 9) ? w.power / 20 : 0;
	if (rad > 11) rad = 11;
	const vu_t *p = &v[tg];
	int8_t desp = (int8_t)((100 - u->mor) / 10);
	if (u->hp_max - u->hp > u->hp_max / 3 * 2) desp += 3;
	int8_t eff = (int8_t)(desp + ST->difficulty / 2), en = 1;
	if (!danger(p->x, p->y, p->z)) eff++;            // цель — если не под своей гранатой (:1565)
	for (uint8_t i = 0; i < c->n; i++) {
		if (i == tg || !(v[i].flags & VU_ALIVE) || v[i].z != p->z || danger(v[i].x, v[i].y, v[i].z)) continue;   // :1584
		int16_t dx = (int16_t)v[i].x - p->x, dy = (int16_t)v[i].y - p->y;
		if ((uint16_t)(dx * dx + dy * dy) > (uint16_t)(rad * rad)) continue;
		if (i == ai_a) { eff -= 4; continue; }       // сам под взрывом
		if (hostile(i)) eff -= 2;
		else if (ai_tss[i] <= intel) { en++; eff++; }
	}
	uint8_t tx = p->x, ty = p->y, tz = p->z;
	if ((desp < 6 && en < 2) || (eff <= 0 && en < 10)) {   // у цели невыгодно — узел лучшей выгоды
		uint8_t xy[2];
		if (!best_node(c, u, v, intel, rad, xy)) return 0;
		tx = xy[0]; ty = xy[1]; tz = u->z;
	}
	uint8_t hand;
	if (bi_grenade(c->page, ai_a, &hand) == 0xFFFF) return 0;
	bi_hands(c->page, c->n);
	bafire_t q;
	q.s.page = c->page; q.s.cells = c->cells; q.s.sx = c->sx; q.s.sy = c->sy; q.s.sz = c->sz;
	q.s.shooter = ai_a; q.s.n = c->n; q.s.tx = tx; q.s.ty = ty; q.s.tz = tz;
	q.s.action = BA_THROW; q.s.acc = u->throwing;
	q.hand = hand; q.tu = cost;
	if (ba_fire(&q)) return 0;                       // далеко или некуда (validateThrow)
	// упала — опасная зона до конца хода (ProjectileFlyBState.cpp:527-532): точка — цель броска, не место падения
	ai_dz[0] = tx; ai_dz[1] = ty; ai_dz[2] = tz; ai_dz[3] = (uint8_t)(rad > 0 ? rad : 1);
	u_get(ai_a, u);
	return 1;
}

// Пуск ракеты по путевым точкам (wayPointAction; цель и точки — bwaypt.c, банк 14): сперва поворот к первой точке
// (карта видна), в следующем такте — пуск. 1 — повернулся, 2 — пустил, 0 — пуска нет
static uint8_t launch_ai(const aictx_t *c, unit_t *u, const vu_t *v, uint8_t intel, uint8_t right,
			 const bitem_t *b, const r_items_t *w)
{
	wpgo_t g = { c, u, v, b, w, ai_a, intel, right, tu_cost(u, w, w->tu_aimed), ai_aim };
	uint8_t r = wp_go(&g);
	if (!r) return 0;
	if (r == 9) { ai_aim = 0; u_get(ai_a, u); return 2; }
	u->dir = (uint8_t)(r - 1);
	u_set(ai_a, u);
	ai_show(c, ai_a, u);
	if (u->seen) bv_cell(u->x, u->y, u->z);
	ai_aim = 1;
	return 1;
}

// Цель i в досягаемости (meleeAttack :1994-2006): поворот к ней, удар — в следующем такте (hit_tick)
static uint8_t aim_hit(const aictx_t *c, unit_t *u, uint8_t i)
{
	unit_t t;
	uint8_t h[2];
	u_get(i, &t);
	uint8_t d = dir_to((int16_t)t.x - u->x, (int16_t)t.y - u->y);
	if (!ai_reach(u, d, &t, h)) return 0;
	u->dir = d;
	u_set(ai_a, u);
	ai_show(c, ai_a, u);
	if (u->seen) bv_cell(u->x, u->y, u->z);
	ai_aim = 1;
	ai_mt = i;
	return 1;
}

// Удар по ai_mt (MeleeAttackBState): после поворота — первый (атака хода), затем снова в том же
// действии, пока после удара хватает времени на следующий и цель на ногах (think :149-163) — эти
// удары атакой не считаются. 0 — ударить нельзя (ai_mt снят)
static uint8_t hit_tick(const aictx_t *c, unit_t *u)
{
	bitem_t b;
	uint8_t right, first = ai_aim, tg = ai_mt, h[2];
	r_items_t w;
	unit_t t;
	ai_aim = 0;
	ai_mt = 0xFF;
	if (!ai_club(c, ai_a, &b, &right, &w)) return 0;
	uint8_t cost = tu_cost(u, &w, w.tu_melee);
	u_get(tg, &t);
	if (u->tu < cost || t.stun >= t.hp || !ai_reach(u, u->dir, &t, h)) return 0;
	bafire_t q;
	q.s.page = c->page; q.s.cells = c->cells; q.s.sx = c->sx; q.s.sy = c->sy; q.s.sz = c->sz;
	q.s.shooter = ai_a; q.s.n = c->n; q.s.tx = h[0]; q.s.ty = h[1]; q.s.tz = t.z;
	q.s.action = BA_HIT; q.s.acc = 0;
	q.hand = right; q.tu = cost;
	if (ba_fire(&q)) return 0;
	u_get(ai_a, u);
	if (first) ai_atk++;
	u_get(tg, &t);
	if (u->tu >= cost && t.alive && t.stun < t.hp) ai_mt = tg;   // ещё удар
	return AI_SEE | AI_HIT;
}

// Ближний бой (meleeAction :1620-1672): ближайшая видимая цель tg в досягаемости — поворот и удар;
// иначе разбег (charging): ближайший известный враг (у пришельцев — и мирные) в 20 клетках и ближе
// запаса времени / 4 + 1, к которому есть путь на время за вычетом удара (selectPointNearTarget —
// у нас путь в клетку цели без последнего шага: шаг в занятую клетку и так останавливает рядом;
// до двух ближайших целей). Путь разбега новые цели не обрывают, в конце — удар. 1 — действовал
static uint8_t melee_ai(const aictx_t *c, unit_t *u, const vu_t *v, uint8_t tg, uint8_t intel, uint8_t cost)
{
	if (u->tu < cost) return 0;
	if (aim_hit(c, u, tg)) return 1;
	if (ai_pi < ai_pn || u->tu <= cost) return 0;    // уже идёт к цели
	uint8_t res = (uint8_t)(u->tu - cost), skip = 0xFF;
	uint16_t lim = (uint16_t)(res / 4) * (res / 4);  // distance < res / 4 + 1
	for (uint8_t tries = 0; tries < 2; tries++) {
		uint8_t e = 0xFF;
		uint16_t best = 0xFFFF;
		for (uint8_t i = 0; i < c->n; i++) {
			if (i == skip || !(v[i].flags & VU_ALIVE) || ai_tss[i] > intel || hostile(i) || v[i].z != u->z) continue;
			int16_t dx = (int16_t)v[i].x - u->x, dy = (int16_t)v[i].y - u->y;
			uint16_t d2 = (uint16_t)(dx * dx + dy * dy);
			if (d2 > 400 || (d2 > lim && d2 != 1)) continue;
			if (d2 < best) { best = d2; e = i; }
		}
		if (e == 0xFF) return 0;
		if (aim_hit(c, u, e)) return 1;
		pf_req_t r;
		r.cells = c->cells; r.sx = c->sx; r.sy = c->sy; r.z = u->z; r.sz = c->sz;
		r.fx = u->x; r.fy = u->y; r.tx = v[e].x; r.ty = v[e].y;
		r.budget = res; r.step = STEP_TU; r.page = c->page;
		uint8_t path[PATH_MAX], n = pf_find(&r, path, PATH_MAX);
		if (n > 1) {
			ai_pn = n - 1;                           // последний шаг — в клетку цели: встать рядом
			ai_res = 0;
			memcpy(ai_path, path, ai_pn);
			ai_pi = 0;
			ai_moved = 1;
			ai_fl = TH_DESP;                         // разбег: новые цели не обрывают (charging)
			ai_face = 0xFF;
			ai_chg = e;
			far_write(TH_CHG_FAR + ai_a, &e, 1);     // setCharging: оценка режима — бой (bthink.c)
			return 0;
		}
		skip = e;
	}
	return 0;
}

// И огнестрельное, и ближнего боя (selectMeleeOrRanged, breact.c ai_modds): выбор — раз на решение
static uint8_t melee_odds(const aictx_t *c, const unit_t *u, uint8_t tg, uint8_t nv, uint8_t ag)
{
	if (!ai_mor) ai_mor = ai_modds(c, u, ai_a, tg, nv, ag) ? 2 : 1;
	return ai_mor == 2;
}

// Атака видимого бойца: 1 — выстрелил. С q — только проверка (setupAttack для bthink.c): 1 — атака
// возможна; в q — оружие, цена выстрела навскидку и цель
static uint8_t attack(const aictx_t *c, unit_t *u, think_t *q)
{
	// цель (selectNearestTarget, validTarget): ближайший не-пришелец, о котором знают (счёт
	// turnsSinceSpotted не больше intelligence) и которого видно без сектора (TileEngine::visible)
	vu_t v[MAX_BUNITS];
	fill_vu(c, v);
	rtab_t tr;
	uint8_t intel = 0, ag = 1, tg = 0xFF, nv = 0;
	if (rtab_open(RES_RULE_UNITS, &tr) && u->type < tr.n) {
		intel = (uint8_t)rtab_word(&tr, u->type, offsetof(r_units_t, intelligence));
		ag = (uint8_t)rtab_word(&tr, u->type, offsetof(r_units_t, aggression));
	}
	uint16_t best = 0xFFFF;
	for (uint8_t i = 0; i < c->n; i++) {
		if (!(v[i].flags & VU_ALIVE) || ai_tss[i] > intel || hostile(i)) continue;
		int16_t dx = (int16_t)v[i].x - u->x, dy = (int16_t)v[i].y - u->y;
		uint16_t d2 = (uint16_t)(dx * dx + dy * dy);
		if (vis_pair(v, c->n, ai_a, i, 0)) { nv++; if (d2 < best) { best = d2; tg = i; } }
	}
	if (q) { q->tg = tg; q->nvis = nv; }
	bitem_t b;
	uint8_t right, hit = 0;
	r_items_t w;
	if (!ai_gun(c, ai_a, &b, &right, &w) || (tg != 0xFF && melee_odds(c, u, tg, nv, ag))) {
		if (!ai_club(c, ai_a, &b, &right, &w)) return 0;
		hit = 1;
	}
	if (q) { q->wpn = hit ? TH_MELEE : TH_RIFLE; q->snap = hit ? 0 : tu_cost(u, &w, w.tu_snap); q->ag = ag; }
	if (!hit && !q && ai_atk < ATK_MAX) {          // ракетница — путь ракеты к известной цели (wayPointAction)
		uint8_t lr = launch_ai(c, u, v, intel, right, &b, &w);
		if (lr) { if (lr == 2) ai_atk++; return 1; }
	}
	if (ai_atk >= ATK_MAX || tg == 0xFF) return 0;
	if (hit) {
		uint8_t cost = tu_cost(u, &w, w.tu_melee);
		return q ? u->tu >= cost : melee_ai(c, u, v, tg, intel, cost);
	}
	if (!q && !ai_aim && gren(c, u, v, tg, intel)) { ai_atk++; return 1; }   // граната — раньше оружия
	if (best > (uint16_t)w.max_range * w.max_range) return 0;
	uint16_t dist = isqrt(best);
	if (dist * dist < best) dist++;                   // TileEngine::distance — вверх
	uint8_t tu_a = tu_cost(u, &w, w.tu_auto), tu_s = tu_cost(u, &w, w.tu_snap), tu_m = tu_cost(u, &w, w.tu_aimed);
	uint8_t tu = u->tu, act = 0, cost = 0;           // selectFireMethod
	if (dist < 4) {
		if (w.tu_auto && tu >= tu_a) { act = BA_AUTOSHOT; cost = tu_a; }
		else if (w.tu_snap && tu >= tu_s) { act = BA_SNAPSHOT; cost = tu_s; }
		else if (w.tu_aimed && tu >= tu_m) { act = BA_AIMEDSHOT; cost = tu_m; }
	} else {
		if (dist > 12 && w.tu_aimed && tu >= tu_m) { act = BA_AIMEDSHOT; cost = tu_m; }
		else if (dist > 12 && dist < 20 && w.tu_snap && tu >= tu_s) { act = BA_SNAPSHOT; cost = tu_s; }
		else if (w.tu_snap && tu >= tu_s) { act = BA_SNAPSHOT; cost = tu_s; }
		else if (w.tu_aimed && tu >= tu_m) { act = BA_AIMEDSHOT; cost = tu_m; }
		else if (w.tu_auto && tu >= tu_a) { act = BA_AUTOSHOT; cost = tu_a; }
	}
	if (!act || q) return act != 0;
	if (!ai_aim) {                                    // сперва поворот: экран покажет карту
		u->dir = dir_to((int16_t)v[tg].x - u->x, (int16_t)v[tg].y - u->y);   // lookAt
		u_set(ai_a, u);
		ai_show(c, ai_a, u);
		if (u->seen) bv_cell(u->x, u->y, u->z);
		ai_aim = 1;
		return 1;
	}
	ai_aim = 0;
	ai_fire(c, ai_a, u, &v[tg], act, cost, right, &b, &w);
	ai_atk++;
	return 1;
}

// Клетки двери сменились: перерисовать и пересчитать маску обзора (тройки x, y, z до #FF)
static void door_cells(const aictx_t *c, const uint8_t *cl, uint8_t n)
{
	bv_cells(cl);
	for (uint8_t i = 0; i < n && cl[i * 3] != 0xFF; i++) {
		vis_cell(c->cells, cl[i * 3], cl[i * 3 + 1], cl[i * 3 + 2], c->page);
	}
}

// Створки НЛО едут — кадр раз в 100 мс (Tile::animate); 1 — ещё едут
static uint8_t door_anim(const aictx_t *c, const dmap_t *m)
{
	uint8_t parts[5], cl[15];
	ai_door = doors_anim(m, parts, cl);
	ai_dtm = (uint8_t)frames;
	for (uint8_t i = 0; parts[i]; i++) bv_tile(parts[i]);
	door_cells(c, cl, 5);
	return ai_door;
}

// Шаг по пути: на виду — с анимацией, иначе сразу. 0 — шагать некуда (путь кончился, время, занято)
static uint8_t step(const aictx_t *c, unit_t *u)
{
	if (ai_pi >= ai_pn) return 0;
	uint8_t d = ai_path[ai_pi];
	int16_t nx = (int16_t)u->x + dir_dx[d], ny = (int16_t)u->y + dir_dy[d];
	if (nx < 0 || ny < 0 || nx >= c->sx || ny >= c->sy) { ai_pn = 0; return 0; }
	dmap_t m;
	m.cells = c->cells; m.sx = c->sx; m.sy = c->sy; m.sz = c->sz; m.page = c->page;
	{                                                // дверь на пути — сперва открыть (UnitWalkBState:
		uint8_t list[12], spent = 0;                 //   unitOpensDoor), шаг — в следующем такте
		memset(list, 0xFF, sizeof list);
		uint8_t r = door_open(&m, u->x, u->y, u->z, d, 0, u->tu, &spent, list, 4);
		if (r == 1) { ai_pn = 0; return 0; }         // не хватило времени — путь прерван
		if (r == 0 || r == 3) {                      // открыл (или створка НЛО ещё едет — ждать)
			u->tu -= spent;
			u->dir = d;
			u_set(ai_a, u);
			ai_show(c, ai_a, u);
			if (r == 0 && !door_anim(c, &m))         // обычная дверь: клетки (пары x, y) — сразу
				for (uint8_t i = 0; i < 4 && list[i * 2] != 0xFF; i++) {
					bv_cell(list[i * 2], list[i * 2 + 1], u->z);
					vis_cell(c->cells, list[i * 2], list[i * 2 + 1], u->z, c->page);
				}
			return 1;
		}
	}
	uint8_t cost = cell_cost(&m, (uint8_t)nx, (uint8_t)ny, u->z, d, STEP_TU);
	if (!cost || u->tu < (uint16_t)cost + ai_res) { ai_pn = 0; return 0; }   // и резерв патруля (ai_res)
	for (uint8_t i = 0; i < c->n; i++) {             // клетка занята — стоп
		unit_t o;
		if (i == ai_a) continue;
		u_get(i, &o);
		if (o.alive && o.z == u->z && o.x == (uint8_t)nx && o.y == (uint8_t)ny) { ai_pn = 0; return 0; }
	}
	uint8_t nz = cell_step_z(&m, u->x, u->y, u->z, (uint8_t)nx, (uint8_t)ny);
	u->tu -= cost;
	u->dir = d;
	ai_pi++;
	if (u->seen && nz == u->z) {                     // на виду: фазами (bwalk.c), клетку сменит середина шага
		u_set(ai_a, u);
		ai_show(c, ai_a, u);
		ai_wx = (uint8_t)nx; ai_wy = (uint8_t)ny;
		bv_walk(ai_a, u->x, u->y, (uint8_t)nx, (uint8_t)ny, u->z, d);
		ai_walk = 1;
		return 1;
	}
	uint8_t ox = u->x, oy = u->y, oz = u->z;
	u->x = (uint8_t)nx; u->y = (uint8_t)ny; u->z = nz;
	u_set(ai_a, u);
	ai_show(c, ai_a, u);
	if (u->seen) { bv_cell(ox, oy, oz); bv_cell(u->x, u->y, u->z); follow(u); }
	moved(c);
	return 1;
}

// Клетки юнита — перерисовать
static void cells(const unit_t *u)
{
	for (uint8_t q = 0; q < u->size * u->size; q++)
		bv_cell((uint8_t)(u->x + (q & 1)), (uint8_t)(u->y + (q >> 1)), u->z);
}

// Пришелец, которого отряд больше не видит, снова невидим: перед каждым действием
// (BattlescapeGame::handleAI:204) и после каждого шага (UnitWalkBState.cpp:197-201) — setVisible(false)
// и calculateFOV. 1 — спрятан (клетки перерисовывает вызывающий)
static uint8_t hide_check(const aictx_t *c, unit_t *u)
{
	if (!u->seen || !u->alive) return 0;
	vu_t v[MAX_BUNITS];
	fill_vu(c, v);
	if (vis_by_xcom(v, c->n, ai_a)) return 0;
	u->seen = 0;
	u_set(ai_a, u);
	ai_show(c, ai_a, u);
	return 1;
}

static uint8_t ai_step(const aictx_t *c);

// Шаг сделан (UnitWalkBState.cpp:204-228): бесконтактная граната рядом взрывается (bproj.c), иначе отряд
// может ответить огнём; и то и другое обрывает путь
static uint8_t stepped(const aictx_t *c)
{
	uint8_t rf = bp_prox((const exreq_t *)c, ai_a) ? AI_SEE | AI_HIT : ai_react(c, ai_a);
	if (rf) ai_pn = 0;
	return rf;
}

// Новый видимый враг на пути (UnitWalkBState:202-216): видимых больше, чем при решении. Бегство и
// разбег ближнего боя (desperate, charging) не обрываются
static uint8_t spotted_new(const aictx_t *c, unit_t *u)
{
	think_t q;
	if ((ai_fl & TH_DESP) || u->faction != FACTION_HOSTILE) return 0;
	attack(c, u, &q);
	uint8_t n = q.nvis, o = ai_nvis;             // сравнения — с копиями (SDCC 4.5)
	return n > o;
}

// Конец хода юнита. Путь засады или бегства (finalAction) — разворот (postPathProcedures :483-525):
// к месту, где появится цель засады, или на 180° — прячется. AI_SEE — повернулся
static uint8_t finish(const aictx_t *c, unit_t *u)
{
	uint8_t d = ai_face, r = 0;
	if (ai_fl & TH_HIDE) d = (uint8_t)((u->dir + 4) & 7);
	if ((ai_fl & TH_FINAL) && d < 8) {
		u->dir = d;
		u_set(ai_a, u);
		ai_show(c, ai_a, u);
		if (u->seen) bv_cell(u->x, u->y, u->z);
		moved(c);
		r = AI_SEE;
	}
	next_alien();
	return r;
}

// Ходит невидимый отряду пришелец (и не целится): экрану — «Hidden Movement» (Map::draw)
static uint8_t hidden(const aictx_t *c)
{
	unit_t u;
	if (ai_a >= c->n || ai_aim) return 0;
	u_get(ai_a, &u);
	return u.seen ? 0 : AI_HIDDEN;
}

uint8_t ai_tick(const aictx_t *c) __banked
{
	memset(ai_hitby, 0, c->nsold * 2);               // resetUnitHitStates — перед действием ИИ
	uint8_t r = ai_step(c);
	return r & AI_DONE ? r : r | hidden(c);
}

static uint8_t ai_step(const aictx_t *c)
{
	unit_t u;
	if (ai_door) {                                   // створки НЛО едут — пришелец ждёт
		uint8_t f = (uint8_t)frames, t = ai_dtm;     // сравнения — с копиями (SDCC 4.5)
		f -= t;
		if (f < 5) return 0;
		dmap_t m;
		m.cells = c->cells; m.sx = c->sx; m.sy = c->sy; m.sz = c->sz; m.page = c->page;
		return door_anim(c, &m) ? 0 : AI_SEE;        // обзор отряда — раз, когда доехали
	}
	if (ai_walk) {                                   // шаг с анимацией
		uint8_t r = bv_walk_tick();
		if (r == 1) {                                // середина: числится в новой клетке
			u_get(ai_a, &u);
			u.x = ai_wx; u.y = ai_wy;
			u_set(ai_a, &u);
			ai_show(c, ai_a, &u);
			follow(&u);
			moved(c);
			return AI_SEE;
		}
		if (r != 2) return 0;
		ai_walk = 0;
		uint8_t rf = stepped(c);
		u_get(ai_a, &u);
		if (hide_check(c, &u)) bv_walk_done();       // ушёл из вида — клетки шага уже без него
		if (u.alive && ai_pi < ai_pn) {
			if (spotted_new(c, &u)) ai_pn = 0;
			else if (step(c, &u)) return AI_SEE;   // следующий шаг — без кадра стойки
		}
		bv_walk_done();
		return AI_SEE | rf;
	}
	for (;;) {
		// второй проход — бойцы под контролем пришельцев (convertToFaction: ходят в тот же ход)
		if (ai_a >= (ai_mcp ? c->nsold : c->n)) {
			if (ai_mcp) break;
			ai_mcp = 1;
			ai_a = 0xFF;
			next_alien();
			continue;
		}
		u_get(ai_a, &u);
		uint8_t f = u.faction;                       // сравнения — с копиями (SDCC 4.5)
		if (!u.alive || f == FACTION_PLAYER || (!ai_mcp && ai_a < c->nsold)) { next_alien(); continue; }
		if (!ai_moved && !ai_atk && !ai_aim && hide_check(c, &u)) cells(&u);   // начал действовать
		// пси-атака — раз за ход, прежде всего прочего (psiAction, bpsi.c)
		if (f == FACTION_HOSTILE && !ai_atk && !ai_aim && !ai_moved && ai_psi(c, ai_a)) { ai_atk++; return AI_SEE | AI_HIT; }
		if (ai_mt != 0xFF) {                         // удар (после поворота) и повторные удары
			uint8_t r = hit_tick(c, &u);
			if (r) return r;
		}
		// Идёт по пути: новый видимый враг его обрывает (UnitWalkBState:202-216, :253), кроме бегства
		// и разбега ближнего боя
		if (ai_pi < ai_pn && spotted_new(c, &u)) ai_pn = 0;
		if (ai_pi >= ai_pn) {                        // решение (AIModule::think)
			if (ai_fl & TH_FINAL) return finish(c, &u);
			// конец пути (postPathProcedures :485-525): разбег — удар по цели, если она в досягаемости;
			// иначе разворот к finalFacing (точка выстрела — к цели)
			if (ai_chg != 0xFF) {
				uint8_t e = ai_chg, no = 0xFF;
				ai_chg = 0xFF;
				far_write(TH_CHG_FAR + ai_a, &no, 1);   // setCharging(0)
				if (aim_hit(c, &u, e)) return AI_SEE;
			}
			if (ai_face < 8) {
				u.dir = ai_face;
				ai_face = 0xFF;
				u_set(ai_a, &u);
				ai_show(c, ai_a, &u);
				if (u.seen) bv_cell(u.x, u.y, u.z);
				moved(c);
				return AI_SEE;
			}
			think_t q;
			memset(&q, 0, sizeof q);
			q.tg = 0xFF;
			uint8_t p[PATH_MAX], n = 0;
			if (!ai_aim) {
				if (ai_dbgn && ai_dbgn <= 4 && !ai_moved) {      // путь патруля от сценария
					memcpy(p, AI_DBGP, ai_dbgn);
					n = ai_dbgn; ai_dbgn = 0;
				} else {
					ai_mor = 0;                      // оружие — заново на это решение
					if (f == FACTION_HOSTILE) q.canatk = attack(c, &u, &q);
					q.moved = ai_moved;
					n = ai_think(c, ai_a, &q, p, PATH_MAX);
					u_get(ai_a, &u);                 // патруль сменил цель-узел (U_TONODE)
					ai_nvis = q.nvis;
				}
			}
			if (ai_aim || q.mode == TH_COMBAT) {
				if (attack(c, &u, 0)) {              // стрелял — в следующем такте думает снова
					if (ai_aim) return AI_SEE | AI_HIT;
					uint8_t rf = ai_react(c, ai_a);  // после выстрела — ответ отряда
					u_get(ai_a, &u);
					if (hide_check(c, &u)) cells(&u);   // мог убить того, кто его видел
					return AI_SEE | AI_HIT | rf;
				}                                    // ближний бой: путь к цели (melee_ai)
			}
			if (n && ai_pi >= ai_pn) {               // патруль, засада, бегство, точка выстрела
				memcpy(ai_path, p, n);
				ai_pn = n; ai_pi = 0;
				ai_moved++;
				ai_fl = q.fl; ai_face = q.face;
				// патруль с огнестрельным в руке бережёт время для огня в ответ: агрессия 0 — 50 %, 1 — 40 %,
				// 2 — 33 % времени хода (AIModule::think :320-333, BattlescapeGame::checkReservedTU :1174-1187)
				uint8_t r = 0, tm = u.tu_max, ag = q.ag;
				if (q.mode == TH_PATROL && q.wpn == TH_RIFLE)
					r = ag == 0 ? tm / 2 : ag == 1 ? (uint8_t)(tm / 5 * 2) : ag == 2 ? tm / 3 : 0;
				ai_res = r;
			}
		}
		if (ai_pi < ai_pn && step(c, &u)) {
			uint8_t rf = 0;
			if (!ai_walk) {                          // шаг без анимации — сразу ответ и проверка вида
				rf = stepped(c);
				u_get(ai_a, &u);
				if (hide_check(c, &u)) cells(&u);
			}
			return AI_SEE | rf;
		}
		return finish(c, &u);                        // по пришельцу на такт
	}
	{                                                // конец хода: двери НЛО закрываются (endTurn)
		uint8_t list[25];                            // 8 клеток и #FF (bv_cells — до #FF)
		dmap_t m;
		m.cells = c->cells; m.sx = c->sx; m.sy = c->sy; m.sz = c->sz; m.page = c->page;
		memset(list, 0xFF, sizeof list);
		door_cells(c, list, doors_close_ufo(&m, list, 8));
	}
	return AI_DONE;
}
