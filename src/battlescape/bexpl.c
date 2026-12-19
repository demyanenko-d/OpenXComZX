// Взрывы (банк 39): гранаты в конце хода (BattlescapeGame::endTurn, REF/OpenXcom/src/Battlescape/
// BattlescapeGame.cpp:374-416), снаряды со взрывчаткой и бесконтактные гранаты (ex_item, зовёт
// bproj.c), площадной взрыв на экране (ExplosionBState::init, ExplosionBState.cpp,
// Explosion.cpp, Map.cpp:1207-1229) и урон по площади (TileEngine::explode, TileEngine.cpp).
// Экран: камера на взрыв, облака X1.PCK и вспышка — bfx.c fx_blast (банк 42). Урон: лучи через 3° по горизонтали (вертикальные лучи оригинала при
// battleExplosionHeight 0 гаснут на соседнем этаже), мощность −10 за клетку и −2 · блокировку
// (heBlock стен и объектов, horizontalBlockage); клетку берёт первый дошедший луч: юниту — урон
// (вблизи и сверху — снизу, иначе — со стороны центра), предметы с бронёй меньше мощности — в пыль.
// Местность — detonate ниже. Чего нет: дыма и огня, юнита из клетки снизу,
// камеры по этажам выше.
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "far.h"
#include "pages.h"
#include "memmap.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "sfx.h"
#include "bsmoke.h"
#include "music.h"
#include "pathfind.h"
#include "loader.h"
#include "units.h"
#include "bitems.h"
#include "bview.h"
#include "bfire.h"
#include "bfx.h"
#include "bact.h"
#include "bexpl.h"
#include "vision.h"
#include "bstage.h"

extern uint8_t hid_on;                   // scr_battle.c: на экране «Hidden Movement» вместо карты

#define DT_IN    2
#define DT_SMOKE 9
#define DT_HE    3
#define DT_STUN  6
#define BT_MELEE 3
#define R_MAX    11                      // радиус (getExplosionRadius ограничен 11)
#define SIDE     (2 * R_MAX + 1)
#define GI_MAX   48                      // предметов на земле в радиусе

// Память банка (build.ps1 ram = #B400; до #BD63 — код дорос до #B13B, прежние #B000.. стали тесны)
static uint8_t __at(0xB400) seen[SIDE * SIDE];       // клетка уже взята лучом
static uint8_t __at(0xB620) ux[MAX_BUNITS];          // юниты: клетка, размер, жив
static uint8_t __at(0xB648) uy[MAX_BUNITS];
static uint8_t __at(0xB670) uz[MAX_BUNITS];
static uint8_t __at(0xB698) us[MAX_BUNITS];
static uint8_t __at(0xB6C0) gi_x[GI_MAX];            // предметы на земле рядом: клетка, запись
static uint8_t __at(0xB6F0) gi_y[GI_MAX];
static uint8_t __at(0xB720) gi_i[GI_MAX];
static uint8_t __at(0xB750) gi_n;
// #B751..#B8B1 свободно (были облака взрыва — теперь bfx.c, банк 42)
static const exreq_t * __at(0xB8B2) Q;
static uint8_t __at(0xB8B4) dead[MAX_BUNITS];        // выбыл от этого взрыва
static uint16_t __at(0xB900) expl[SIDE * SIDE];      // Tile::setExplosive: наибольшая мощность луча (до #BD22)
static uint8_t __at(0xBD30) ex_ndet;                 // клеток с разрушенными частями (последний взрыв; сценарии)
static uint8_t __at(0xBD40) eq[8][4];                // цепные взрывы местности: x, y, z, мощность (HE_Strength)
static uint8_t __at(0xBD60) eq_n;
static uint8_t __at(0xBD61) ex_quiet;                // без экрана (крушение НЛО при сборке карты)
static uint8_t __at(0xBD62) ex_ncrash;               // взорвалось источников питания (сценарии)
// Цели миссии (SavedBattleGame _objectiveType, _objectivesNeeded, _objectivesDestroyed; сценарии читают)
// сохранение боя (bsave.c reg[]) копирует эту память по адресу — двигать только вместе с ним (#BD62..#BD6B)
static uint8_t __at(0xBD63) ob_type;                 // targetType целей; #FF — нет
static uint16_t __at(0xBD64) ob_need;
static uint16_t __at(0xBD66) ob_done;
static uint8_t __at(0xBD68) ob_pop;                  // missionComplete: окно ждёт показа
static uint8_t __at(0xBD69) ob_at[3];                // первая клетка с целью (x, y, z; сценарии)
static uint8_t __at(0xBD6C) ex_by;                   // кто стрелял (#FF — никто: гранаты, местность)
static uint8_t __at(0xBD6D) ex_byf;                  // его сторона
static uint8_t __at(0xBD6E) ex_nhit;                 // частей местности снесено пулями (сценарии: 8D:3D6E; с начала программы)

// sin(3° · k), Q8
static const int16_t sin8[120] = {
	0, 13, 27, 40, 53, 66, 79, 92, 104, 116, 128, 139, 150, 161, 171,
	181, 190, 199, 207, 215, 222, 228, 234, 239, 243, 247, 250, 253, 255, 256,
	256, 256, 255, 253, 250, 247, 243, 239, 234, 228, 222, 215, 207, 199, 190,
	181, 171, 161, 150, 139, 128, 116, 104, 92, 79, 66, 53, 40, 27, 13,
	0, -13, -27, -40, -53, -66, -79, -92, -104, -116, -128, -139, -150, -161, -171,
	-181, -190, -199, -207, -215, -222, -228, -234, -239, -243, -247, -250, -253, -255, -256,
	-256, -256, -255, -253, -250, -247, -243, -239, -234, -228, -222, -215, -207, -199, -190,
	-181, -171, -161, -150, -139, -128, -116, -104, -92, -79, -66, -53, -40, -27, -13,
};

static void u_get(uint8_t i, unit_t *u) { far_read(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u); }
static void u_set(uint8_t i, const unit_t *u) { far_write(UNITS_FAR + (uint16_t)i * sizeof *u, u, sizeof *u); }

static far_t bi_at(uint16_t i) { return FAR(Q->page + 1, TL_BITEMS) + i * sizeof(bitem_t); }

// ---------------------------------------------------------------- урон
static far_t cell_at(uint8_t x, uint8_t y, uint8_t z)
{
	return Q->cells + ((uint32_t)((uint16_t)z * Q->sy + y) * Q->sx + x) * 4;
}

static uint8_t cell(int16_t x, int16_t y, uint8_t z, uint8_t *c)
{
	if (x < 0 || y < 0 || x >= Q->sx || y >= Q->sy) { c[0] = c[1] = c[2] = c[3] = 0; return 0; }
	far_read(cell_at((uint8_t)x, (uint8_t)y, z), c, 4);
	return 1;
}

static uint8_t bigw(uint8_t obj) { return obj ? far_byte(FAR(Q->page + 1, TL_BIGW) + obj) : 0; }

// TileEngine::blockage для HE: heBlock части; у объекта с направлением — большие стены, что
// не стоят на пути в эту сторону, не мешают (и диагональные — из клетки взрыва)
static const uint16_t excl[8] = { 0x1D0, 0x090, 0x2B0, 0x230, 0x270, 0x060, 0x1E0, 0x1C0 };
static uint8_t blk(const uint8_t *c, uint8_t slot, int8_t dir, uint8_t orig)
{
	uint8_t p = c[slot];
	if (!p) return 0;
	if (dir >= 0) {
		uint8_t w = bigw(c[3]);
		if (orig && (w == 2 || w == 3)) return 0;
		if (w < 10 && ((excl[dir] >> w) & 1)) return 0;
	}
	return far_byte(FAR(Q->page + 2, TV_PROPS) + (uint16_t)p * TV_PSIZE + 1);
}

// TileEngine::horizontalBlockage (тип урона не DT_NONE): стены между клетками, на диагонали —
// половины обеих обходных, объекты соседей; объект своей клетки (если не skip) и большая стена
// клетки назначения
static int16_t hblock(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t z, uint8_t skip)
{
	static const int8_t dirs[9] = { 7, 0, 1, 6, -1, 2, 5, 4, 3 };   // (dx + 1) + (dy + 1) * 3
	int8_t d = dirs[(x1 - x0 + 1) + (y1 - y0 + 1) * 3];
	if (d < 0) return 0;
	uint8_t s[4], e[4], a[4], b[4];
	cell(x0, y0, z, s);
	cell(x1, y1, z, e);
	int16_t r = 0;
	switch (d) {
	case 0: r = blk(s, 2, -1, 0); break;
	case 2: r = blk(e, 1, -1, 0); break;
	case 4: r = blk(e, 2, -1, 0); break;
	case 6: r = blk(s, 1, -1, 0); break;
	case 1:                                  // NE: a — восток, b — север
		cell(x0 + 1, y0, z, a); cell(x0, y0 - 1, z, b);
		r = (blk(s, 2, -1, 0) + blk(e, 1, -1, 0)) / 2 + (blk(a, 1, -1, 0) + blk(a, 2, -1, 0)) / 2
			+ (blk(b, 3, 4, 0) + blk(a, 3, 6, 0)) / 2;
		break;
	case 3:                                  // SE: a — восток, b — юг
		cell(x0 + 1, y0, z, a); cell(x0, y0 + 1, z, b);
		r = (blk(e, 1, -1, 0) + blk(e, 2, -1, 0)) / 2 + (blk(a, 1, -1, 0) + blk(b, 2, -1, 0)) / 2
			+ (blk(b, 3, 0, 0) + blk(a, 3, 6, 0)) / 2;
		break;
	case 5:                                  // SW: a — запад, b — юг
		cell(x0 - 1, y0, z, a); cell(x0, y0 + 1, z, b);
		r = (blk(e, 2, -1, 0) + blk(s, 1, -1, 0)) / 2 + (blk(b, 1, -1, 0) + blk(b, 2, -1, 0)) / 2
			+ (blk(b, 3, 0, 0) + blk(a, 3, 2, 0)) / 2;
		break;
	default:                                 // NW: a — запад, b — север
		cell(x0 - 1, y0, z, a); cell(x0, y0 - 1, z, b);
		r = (blk(s, 1, -1, 0) + blk(s, 2, -1, 0)) / 2 + (blk(b, 1, -1, 0) + blk(a, 2, -1, 0)) / 2
			+ (blk(b, 3, 4, 0) + blk(a, 3, 2, 0)) / 2;
		break;
	}
	if (!skip) r += blk(s, 3, d, 0);
	if (bigw(e[3])) r += blk(e, 3, (int8_t)((d + 4) & 7), 1);
	return r;
}

// Клетка (x, y) взята лучом мощностью p: юниту в ней — урон, предметы слабее — в пыль
static void hit_cell(int16_t x, int16_t y, uint8_t z, int16_t p, uint8_t type, int16_t cx, int16_t cy)
{
	// огонь и дым в клетке (bsmoke.c, TileEngine.cpp:1361-1393); дым юнитов не бьёт
	if (type == DT_IN || type == DT_SMOKE) fs_explode((uint8_t)x, (uint8_t)y, z, type);
	if (type == DT_SMOKE) return;
	for (uint8_t i = 0; i < Q->n; i++) {
		if (!us[i] || uz[i] != z) continue;
		uint8_t sz = us[i] & 0x7F;
		if (x < ux[i] || y < uy[i] || x >= ux[i] + sz || y >= uy[i] + sz) continue;
		unit_t v;
		dmg_t d;
		u_get(i, &v);
		if (type == DT_IN) {                     // огонь: 5..10 · модификатор, без брони (:1377-1387)
			uint8_t dm = fs_firehit(v.armor_rule);
			v.hp = dm >= v.hp ? 0 : (uint8_t)(v.hp - dm);
			if (!v.hp || v.stun >= v.hp) { v.alive = 0; us[i] = 0; dead[i] = 1; }
			u_set(i, &v);
			continue;
		}
		d.power = (uint16_t)p; d.type = type;
		int16_t dx = x - cx, dy = y - cy;
		if (type == DT_HE ? (dx > -2 && dx < 2 && dy > -2 && dy < 2) : (dx * dx + dy * dy < 4))
			d.rx = d.ry = d.rz = 0;          // в центре взрыва — снизу
		else { d.rx = -dx; d.ry = -dy; d.rz = 5; }
		d.dir = v.dir; d.height = v.kneel ? v.h_kneel : v.h_stand; d.armor_rule = v.armor_rule;
		memcpy(d.armor, v.armor, 5);
		d.hp = v.hp; d.stun = v.stun;
		d.wu = v.faction == FACTION_PLAYER && i < MAX_UNITS ? i : 0xFF;   // раны — бойцам X-COM
		d.page = Q->page;
		fire_damage(&d);
		memcpy(v.armor, d.armor, 5);
		v.hp = d.hp; v.stun = d.stun;
		v.mor = d.mor >= v.mor ? 0 : v.mor - d.mor;
		if (!v.hp || v.stun >= v.hp) { v.alive = 0; us[i] = 0; dead[i] = 1; }
		u_set(i, &v);
		// взрыв от выстрела: стрелку — опыт меткости за чужого (TileEngine::explode :1397-1400)
		uint8_t by = ex_by, bf = ex_byf, vf = v.faction;   // сравнения — с копиями (SDCC 4.5)
		if (by != 0xFF && bf == FACTION_PLAYER && vf != bf) ba_exp(by, EXP_FIRE);
	}
	if (type != DT_HE) return;
	rtab_t t;
	if (!rtab_open(RES_RULE_ITEMS, &t)) return;
	for (uint8_t k = 0; k < gi_n; k++) {
		if (gi_x[k] != x || gi_y[k] != y || gi_i[k] == 0xFF) continue;
		bitem_t b;
		far_read(bi_at(gi_i[k]), &b, sizeof b);
		if (b.owner != BI_GROUND || b.item >= t.n) continue;
		if (p > (int16_t)(uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, armor))) {
			far_fill(bi_at(gi_i[k]), BI_NONE, 1);
			gi_i[k] = 0xFF;
		}
	}
}

static void explode(int16_t vx, int16_t vy, int16_t vz, int16_t power, uint8_t type, uint8_t radius)
{
	if (type == DT_IN) power /= 2;
	int16_t tx = vx >> 4, ty = vy >> 4;
	uint8_t tz = (uint8_t)(vz / 24);
	memset(seen, 0, sizeof seen);
	memset(expl, 0, sizeof expl);
	uint8_t c[4];
	cell(tx, ty, tz, c);
	uint8_t diag = bigw(c[3]);               // диагональная большая стена в клетке взрыва
	if (diag != 2 && diag != 3) diag = 0;
	int8_t side = 0;
	if (diag == 3) side = (vx % 16 - vy % 16) > 0 ? 1 : -1;
	if (diag == 2) side = (vx % 16 + vy % 16 - 15) > 0 ? 1 : -1;
	for (uint8_t k = 0; k < 120; k++) {      // te = 3° · k
		int16_t sn = sin8[k], cs = sin8[k < 90 ? k + 30 : k - 90];
		int16_t x = tx, y = ty, ox, oy, p = power;
		uint8_t l = 0;
		while (p > 0 && l <= radius) {
			uint16_t si = (uint16_t)(x - tx + R_MAX) + (uint16_t)(y - ty + R_MAX) * SIDE;
			if (type == DT_HE && (uint16_t)p > expl[si]) expl[si] = (uint16_t)p;   // setExplosive(power_)
			if (!seen[si]) { seen[si] = 1; hit_cell(x, y, tz, p, type, tx, ty); }
			l++;
			ox = x; oy = y;
			x = ((tx << 8) + 128 + l * sn) >> 8;
			y = ((ty << 8) + 128 + l * cs) >> 8;
			if (x < 0 || y < 0 || x >= Q->sx || y >= Q->sy) break;
			p -= 10;
			uint8_t skip = 0;
			if (l == 1) {                    // первый шаг: объект клетки взрыва не мешает (/Volutar)
				uint16_t te = (uint16_t)k * 3;
				skip = !diag;
				if (diag == 2 && ((side < 0 && te >= 135 && te < 315) || (side > 0 && (te < 135 || te > 315)))) skip = 1;
				if (diag == 3 && ((side > 0 && te >= 45 && te < 225) || (side < 0 && (te < 45 || te > 225)))) skip = 1;
			}
			p -= hblock(ox, oy, x, y, tz, skip) * 2;
		}
	}
}

// ---------------------------------------------------------------- разрушение местности
// TileEngine::detonate (TileEngine.cpp:1491-1603) и Tile::destroy (Tile.cpp:466-494): по клетке с
// мощностью e — потолок (пол клетки выше), стены соседей с востока и юга, свои пол, стены и объект,
// большие стены соседей с севера и запада; часть сносится, пока 2 · броня ≤ остатка (броня 255 —
// вечная, гравилифт не сносится), остаток −= 2 · броня, на её место — Die_MCD (в слот своего типа).
// Снесена часть с targetType целей миссии — detonate вернул objective (TileEngine.cpp:1566-1567),
// explode зовёт addDestroyedObjective раз на клетку (:1468-1471) — ob_hit ниже.
// Чего нет: огня и дыма, выжженной земли на этаже 0 (пол без Die_MCD там остаётся).
static uint8_t prop(uint8_t part, uint8_t k)
{
	return far_byte(FAR(Q->page + 2, TV_PROPS) + (uint16_t)part * TV_PSIZE + k);
}

static void ob_hit(void);

static void detonate(int16_t x, int16_t y, uint8_t z, uint16_t e)
{
	uint8_t ot = ob_type, obj = 0;           // копия (SDCC 4.5: сравнение с глобальной)
	static const int8_t dx[9] = { 0, 1, 0, 0, 0, 0, 0, 0, -1 }, dy[9] = { 0, 0, 1, 0, 0, 0, 0, -1, 0 };
	static const uint8_t slot[9] = { 0, 1, 2, 0, 1, 2, 3, 3, 3 };   // O_FLOOR, O_WESTWALL, O_NORTHWALL, O_OBJECT
	uint8_t bwd = 1, skipnw = 0;
	for (int8_t i = 8; i >= 0; i--) {
		int16_t cx = x + dx[i], cy = y + dy[i];
		uint8_t cz = (uint8_t)(z + (i == 0));
		if (cx < 0 || cy < 0 || cx >= Q->sx || cy >= Q->sy || cz >= Q->sz) continue;
		uint8_t c[4];
		far_t a = cell_at((uint8_t)cx, (uint8_t)cy, cz);
		far_read(a, c, 4);
		uint8_t s = slot[i], p = c[s];
		if (!p) continue;
		uint8_t bw = bigw(p);
		if (i > 6 && !(bw == 1 || bw == 8 || (i == 8 && bw == 6) || (i == 7 && bw == 7))) continue;
		if (bw) skipnw = 1;
		if (!bwd && i < 6) continue;
		if (skipnw && (i == 2 || i == 1)) continue;
		uint16_t rem = e;
		if (i == 6 && (bw == 2 || bw == 3) && 2 * (uint16_t)prop(p, 0) > rem) bwd = 0;
		uint8_t changed = 0;
		for (;;) {
			p = c[s];
			if (!p) break;
			uint8_t ar = prop(p, 0);
			if (ar == 255 || 2 * (uint16_t)ar > rem) break;
			if (far_byte(FAR(Q->page, PF_FLAGS) + p) & 16) break;   // гравилифт
			if (i == 6) {
				if (bw == 2 || bw == 3) bwd = 1;
				if (bw == 6 || bw == 7 || bw == 8) skipnw = 0;
			}
			rem -= 2 * (uint16_t)ar;
			uint8_t he = prop(p, 6), die = prop(p, 2);
			if (he && eq_n < 8) {                // часть взрывчатая (HE_Strength) — взорвётся следом
				uint8_t *q = eq[eq_n++];
				q[0] = (uint8_t)cx; q[1] = (uint8_t)cy; q[2] = cz; q[3] = he;
			}
			if (!die && s == 0 && cz == 0) break;   // пол земли без Die_MCD — остаётся (выжженной земли нет)
			if (prop(p, 10) == ot) obj = 1;     // Tile::destroy: getSpecialType() == objectiveType
			c[s] = 0;
			changed = 1;
			if (die) { s = far_byte(FAR(Q->page + 2, TV_TYPE) + die) & 3; c[s] = die; }
		}
		if (!changed) continue;
		ex_ndet++;
		// вид — одной пересборкой в detonate_all (bv_cell на каждую клетку стоил ~4 кадра)
		far_write(a, c, 4);
		vis_cell(Q->cells, (uint8_t)cx, (uint8_t)cy, cz, Q->page);
	}
	if (obj) ob_hit();
}

// Пола нет (снесён или часть без пола): падать дальше
static uint8_t floorless(uint8_t x, uint8_t y, uint8_t z)
{
	uint8_t f = far_byte(cell_at(x, y, z));
	return !f || (far_byte(FAR(Q->page, PF_FLAGS) + f) & 1);
}

// TileEngine::applyGravity: юнит (не летающий, 1x1) и предметы над выбитым полом падают до этажа с
// полом (у нас — сразу, без UnitFallBState)
static void gravity(void)
{
	for (uint8_t i = 0; i < Q->n; i++) {
		unit_t v;
		u_get(i, &v);
		if (!v.alive || v.fly || v.size != 1) continue;
		uint8_t z = v.z;
		while (z && floorless(v.x, v.y, z)) z--;
		if (z == v.z) continue;
		v.z = z;
		u_set(i, &v);
		runit_t r;                           // запись для вида (как ru_write в bact.c)
		r.x = v.x; r.y = v.y; r.z = v.z; r.dir = v.dir;
		r.flags = (v.seen && (v.sheet || v.type == 0xFFFF) ? RU_ALIVE : 0) | (v.kneel ? RU_KNEEL : 0);
		r.sheet = v.sheet;
		r.pad[0] = r.pad[1] = 0;
		far_write(FAR(Q->page + 1, TL_RUNITS) + (uint16_t)i * sizeof r, &r, sizeof r);
	}
	for (uint16_t i = 0; i < BI_MAX; i++) {
		bitem_t b;
		far_read(bi_at(i), &b, sizeof b);
		if (b.owner != BI_GROUND || !b.z || !floorless(b.x, b.y, b.z)) continue;
		while (b.z && floorless(b.x, b.y, b.z)) b.z--;
		far_write(bi_at(i), &b, sizeof b);
	}
}

static void detonate_all(int16_t tx, int16_t ty, uint8_t tz)
{
	ex_ndet = 0;
	for (uint16_t si = 0; si < SIDE * SIDE; si++) {
		if (!expl[si]) continue;
		detonate(tx - R_MAX + (int16_t)(si % SIDE), ty - R_MAX + (int16_t)(si / SIDE), tz, expl[si]);
	}
	if (ex_ndet) gravity();
	bv_redraw();                             // вид — заново (снесённые части)
}

// Площадной взрыв мощностью power (тип, радиус, первый кадр X1.PCK; -1 — EXPLOSION_OFFSET) в точке
// (вокселях): экран
// (quiet — без него: крушение НЛО при сборке карты), затем урон; выбывшие — со сцены
static void blast_at(int16_t vx, int16_t vy, int16_t vz, uint16_t power, uint8_t type, uint8_t rad, int16_t anim)
{
	uint8_t tz = (uint8_t)(vz / 24);
	if (!ex_quiet) {
		if (tz != bv_level()) bv_set_level(tz, 0);
		bv_center((uint8_t)(vx >> 4), (uint8_t)(vy >> 4));   // centerOnPosition
		bv_draw();
		// ExplosionBState.cpp:103-111: кадр — hitAnimation или explosionOffset (vars.rul:39 — у TFTD 8,
		// у UFO 0, Mod.cpp:147); под водой — на EXPLODE_FRAMES (8) раньше: подводные облака
		if (anim < 0) anim = res_game() == 2 ? 8 : 0;
		if (bat_depth()) anim -= 8;
		if (anim < 0) anim = 0;
		fx_blast(Q->page, vx, vy, vz, power, anim);
	}
	// юниты и предметы на земле рядом — в память банка
	unit_t v;
	for (uint8_t i = 0; i < Q->n; i++) {
		u_get(i, &v);
		ux[i] = v.x; uy[i] = v.y; uz[i] = v.z; dead[i] = 0;
		us[i] = v.alive ? v.size : 0;
	}
	gi_n = 0;
	for (uint16_t i = 0; i < BI_MAX && gi_n < GI_MAX; i++) {
		bitem_t b;
		far_read(bi_at(i), &b, sizeof b);
		if (b.owner != BI_GROUND || b.z != tz) continue;
		int16_t dx = (int16_t)b.x - (vx >> 4), dy = (int16_t)b.y - (vy >> 4);
		if (dx < -R_MAX || dx > R_MAX || dy < -R_MAX || dy > R_MAX) continue;
		gi_x[gi_n] = b.x; gi_y[gi_n] = b.y; gi_i[gi_n] = (uint8_t)i; gi_n++;
	}
	explode(vx, vy, vz, (int16_t)power, type, rad);
	if (type == DT_HE) detonate_all(vx >> 4, vy >> 4, tz);   // местность (только HE)
	fl_rebuild(Q->page);                     // сгоревшее — с пола; огонь и дым — виду
	bv_sync(Q->n);
	if ((type == DT_IN || type == DT_SMOKE) && !ex_quiet) bv_redraw();   // новый огонь и дым
	for (uint8_t k = 0; k < gi_n; k++)
		if (gi_i[k] == 0xFF) bv_cell(gi_x[k], gi_y[k], tz);
	for (uint8_t i = 0; i < Q->n; i++) {     // checkForCasualties: мораль — при гибели (не оглушении)
		if (!dead[i]) continue;
		unit_t v;
		u_get(i, &v);
		if (!v.hp) ba_morale(i, ex_by, Q->n);   // убийца — стрелок (checkForCasualties(_item, _unit))
		ba_kill(Q->page, i, Q->n, type);     // HE — без падения (UnitDieBState)
	}
}

// Цепные взрывы местности (Tile::destroy -> setExplosive(HE_Strength); checkForTerrainExplosions ->
// ExplosionBState: мощность — HE_Strength, радиус — мощность/10, тип — HE): по очереди, пока есть
static void chain(void)
{
	for (uint8_t k = 0; k < 16 && eq_n; k++) {
		eq_n--;
		const uint8_t *e = eq[eq_n];
		blast_at((int16_t)e[0] * 16 + 8, (int16_t)e[1] * 16 + 8, (int16_t)e[2] * 24, e[3], DT_HE,
			 (uint8_t)(e[3] / 10 > R_MAX ? R_MAX : e[3] / 10), -1);
	}
	eq_n = 0;
}

// Радиус площадного взрыва предмета w (RuleItem::getExplosionRadius, RuleItem.cpp:541-571); 0 — взрыва
// нет: точечное попадание или оружие ближнего боя (ExplosionBState::init :78-80), мощность 0 (:139-142)
static uint8_t radius(const r_items_t *w)
{
	int16_t rad = w->blast_radius;
	uint8_t dt = w->damage_type;
	if (rad < 0) rad = dt == DT_IN ? w->power / 30 + 1 : (dt == DT_HE || dt == DT_STUN || dt == 9) ? w->power / 20 : 0;
	if (rad > R_MAX) rad = R_MAX;
	return w->battle_type == BT_MELEE || !w->power ? 0 : (uint8_t)rad;
}

// Взрыв предмета item (RuleItem::getExplosionRadius, power, damageType, hitAnimation) и цепь за ним
static void blast(int16_t vx, int16_t vy, int16_t vz, uint16_t item)
{
	rtab_t t;
	r_items_t w;
	if (!rtab_open(RES_RULE_ITEMS, &t) || item >= t.n) return;
	rtab_get(&t, item, &w);
	uint8_t rad = radius(&w);
	if (!rad) return;
	eq_n = 0;
	blast_at(vx, vy, vz, w.power, w.damage_type, rad, w.hit_animation);
	chain();
}

// Взрыв предмета item в точке v (воксели): снаряд со взрывчаткой, бесконтактная граната (bproj.c, банк 42).
// by — стрелок (#FF — никто): убийца для морали и опыт. Во время «Hidden Movement» карта на время
// взрыва — на экране (большой взрыв виден всегда, Map.cpp:207-221)
void ex_item(const exreq_t *q, const int16_t *v, uint16_t item, uint8_t by) __banked
{
	Q = q;
	ex_quiet = 0;
	ex_by = by;
	if (by != 0xFF) ex_byf = far_byte(UNITS_FAR + (uint16_t)by * sizeof(unit_t) + offsetof(unit_t, faction));
	uint8_t h = hid_on;
	if (h) bv_message(0);
	blast(v[0], v[1], v[2], item);
	if (h) bv_message(1);
	ex_by = 0xFF;
}

// Взрыв выбывшего юнита u со SPECAB_EXPLODEONDEATH / BURN_AND_EXPLODE (кибердиск, биодрон: TileEngine.cpp
// :1173-1180, ExplosionBState.cpp:87-90, 281-288): HE мощностью power предмета corpseGeoscape его брони,
// радиус — его blastRadius, точка — угол клетки юнита; затем цепь взрывов местности. by — кто его убил.
// Огня (BURN) у нас нет — только взрыв
void ex_unit(const exreq_t *q, uint8_t u, uint8_t by) __banked
{
	rtab_t t;
	r_items_t w;
	unit_t v;
	far_read(UNITS_FAR + (uint16_t)u * sizeof v, &v, sizeof v);
	if (!rtab_open(RES_RULE_ARMORS, &t) || v.armor_rule >= t.n) return;
	uint16_t c = rtab_word(&t, v.armor_rule, offsetof(r_armors_t, corpse_geo));
	if (!rtab_open(RES_RULE_ITEMS, &t) || c >= t.n) return;
	rtab_get(&t, c, &w);
	uint8_t rad = radius(&w);
	if (!rad) return;
	Q = q;
	ex_quiet = 0;
	ex_by = by;
	if (by != 0xFF) ex_byf = far_byte(UNITS_FAR + (uint16_t)by * sizeof(unit_t) + offsetof(unit_t, faction));
	uint8_t h = hid_on;
	if (h) bv_message(0);
	eq_n = 0;
	blast_at((int16_t)v.x * 16, (int16_t)v.y * 16, (int16_t)v.z * 24, w.power, DT_HE, rad, -1);
	chain();
	if (h) bv_message(1);
	ex_by = 0xFF;
}

// BattlescapeGenerator::fuelPowerSources (:1790-1803; до взрывов крушения — :621-629): в каждую клетку с объектом
// UFO_POWER_SOURCE (specialType 2) — предмет топлива на землю (vars.rul alienFuel: STR_ELERIUM_115 у UFO, STR_ZRBITE
// у TFTD); разбор даёт за него alienFuel·количество (bdeb.c). Оригинал не кладёт, если у блока карты свои предметы
// (_generateFuel) — у нас кладёт всегда
static void fuel_sources(const exreq_t *q)
{
	uint16_t fuel = gv.alien_fuel, i = 0;
	if (fuel == 0xFFFF) return;
	Q = q;
	far_t tb = FAR(q->page + 1, TL_BITEMS);
	for (uint8_t z = 0; z < q->sz; z++)
		for (uint8_t y = 0; y < q->sy; y++)
			for (uint8_t x = 0; x < q->sx; x++) {
				uint8_t o = far_byte(cell_at(x, y, z) + 3);
				if (!o || prop(o, 10) != 2) continue;
				bitem_t b;
				for (; i < BI_MAX && far_byte(tb + i * sizeof b) != BI_NONE; i++) ;   // свободная запись
				if (i == BI_MAX) return;
				b.owner = BI_GROUND; b.slot = BI_DROP; b.x = x; b.y = y; b.z = z;
				b.item = fuel; b.ammo = 0xFFFF; b.rounds = 0;
				far_write(tb + i * sizeof b, &b, sizeof b);
				bi_used((uint8_t)(i + 1));
			}
}

// BattlescapeGenerator::explodePowerSources (BattlescapeGenerator.cpp:1808-1830): у сбитого НЛО каждый
// объект UFO_POWER_SOURCE (specialType 2) с шансом 75 % взрывается — HE 180 + 0..70, радиус 10, точка —
// угол клетки на середине высоты; затем цепь взрывов местности. Без экрана (идёт сборка карты). Сначала — топливо в
// источники (fuelPowerSources); взрывы — только у сбитого НЛО (scr_battle.c mis_crash) и не в следующей фазе (bt_stage)
extern uint8_t mis_crash;
void ex_crash(const exreq_t *q) __banked
{
	fuel_sources(q);
	if (!mis_crash || far_byte(FAR(0x4E, 0x3812))) return;   // scr_battle.c bt_stage (память банка 31)
	Q = q;
	ex_quiet = 1;
	ex_by = 0xFF;
	eq_n = ex_ncrash = 0;
	for (uint8_t z = 0; z < q->sz; z++)
		for (uint8_t y = 0; y < q->sy; y++)
			for (uint8_t x = 0; x < q->sx; x++) {
				uint8_t o = far_byte(cell_at(x, y, z) + 3);
				if (!o || prop(o, 10) != 2 || !rng_percent(75)) continue;
				ex_ncrash++;
				blast_at((int16_t)x * 16, (int16_t)y * 16, (int16_t)z * 24 + 12, 180 + rng_range(0, 70), DT_HE, 10, -1);
			}
	chain();
	ex_quiet = 0;
}

// ex_turn (гранаты в конце хода) — в bproj.c (банк 42): у банка 39 кончилось место

// ---------------------------------------------------------------- цели миссии
// SavedBattleGame::addDestroyedObjective (SavedBattleGame.cpp:1202-1219): пока не все снесены — плюс
// одна; стали все — у MUST_DESTROY бой кончится в конце хода (BattlescapeGame.cpp:483; autoEndBattle
// при выключенном battleAutoEnd ничего не делает), у прочих — окно objectivePopup (missionComplete,
// BattlescapeGame.cpp:804-815: очередь окон показывается после хода)
static void ob_hit(void)
{
	uint16_t d = ob_done, nd = ob_need;
	if (nd && d == nd) return;
	ob_done = ++d;
	if (d == nd && ob_type != SPECIAL_MUST_DESTROY) ob_pop = 1;
}

// BattlescapeGenerator::setupObjectives (BattlescapeGenerator.cpp:2988-3022): у развёртывания есть
// objectiveType — считаются части карты (пол, стены, объект) с таким targetType; есть хоть одна —
// тип целей и их число (objectivesRequired, если он не 0 и не больше найденных), снесённых — 0.
// Новый бой (fresh) — целей нет (_objectiveType -1); следующая фаза без целей прежние не трогает
void ex_obj_setup(uint8_t page, uint16_t dep, uint8_t fresh) __banked
{
	rtab_t t;
	if (fresh) { ob_type = 0xFF; ob_need = ob_done = 0; }
	ob_pop = 0;
	if (dep == 0xFFFF || !rtab_open(RES_RULE_ALIENDEPLOYMENTS, &t) || dep >= t.n) return;
	uint16_t w = rtab_word(&t, dep, offsetof(r_alienDeployments_t, objective_type));
	uint8_t type = (uint8_t)w, req = (uint8_t)(w >> 8), at[3];
	if (type == 0xFF) return;                // -1: целей нет
	uint16_t n = st_objcount(page, type, at); // части с этим targetType (bloot.c, банк 40: этот полон)
	if (!n) return;
	ob_type = type;
	ob_need = !req || n < req ? n : req;
	ob_done = 0;
	memcpy(ob_at, at, 3);
}

uint8_t ex_obj(void) __banked
{
	uint16_t d = ob_done, nd = ob_need;
	uint8_t r = nd && d == nd ? OB_ALL : 0;
	if (ob_type == SPECIAL_MUST_DESTROY) r |= OB_MUST;
	return r;
}

uint8_t ex_obj_pop(void) __banked
{
	uint8_t p = ob_pop;
	ob_pop = 0;
	return p;
}

// Пуля по части местности (TileEngine::hit :1118-1131; Tile::damage, Tile::destroy): мощность — случайно 25–75 %, часть
// part (V_FLOOR..V_OBJECT — слот клетки) сносится, если мощность не меньше её брони (броня 255 и гравилифт — никогда), на её
// место — Die_MCD (в слот своего типа), взрывчатая (HE_Strength) — цепным взрывом; снесена часть цели миссии — счёт
// (addDestroyedObjective). Пол земли без Die_MCD остаётся, как у detonate (выжженной земли нет)
void ex_hit_tile(const exreq_t *q, int16_t vx, int16_t vy, int16_t vz, uint8_t part, uint16_t power) __banked
{
	Q = q;
	uint8_t s = part, ot = ob_type;              // копии (SDCC 4.5)
	if (vx < 0 || vy < 0 || vz < 0 || s > 3) return;
	uint8_t x = (uint8_t)(vx >> 4), y = (uint8_t)(vy >> 4), z = (uint8_t)(vz / 24);
	if (x >= Q->sx || y >= Q->sy || z >= Q->sz) return;
	uint16_t r = rng_range(power / 4, power * 3 / 4);
	far_t a = cell_at(x, y, z);
	uint8_t c[4];
	far_read(a, c, 4);
	uint8_t p = c[s];
	if (!p) return;
	uint8_t ar = prop(p, 0);
	if (ar == 255 || r < ar || (far_byte(FAR(Q->page, PF_FLAGS) + p) & 16)) return;
	uint8_t die = prop(p, 2), he = prop(p, 6);
	if (!die && s == 0 && z == 0) return;
	uint8_t obj = prop(p, 10) == ot;
	c[s] = 0;
	if (die) { s = far_byte(FAR(Q->page + 2, TV_TYPE) + die) & 3; c[s] = die; }
	far_write(a, c, 4);
	ex_nhit++;
	vis_cell(Q->cells, x, y, z, Q->page);
	if (obj) ob_hit();
	if (!part) gravity();                        // пол выбит — стоявшее над ним падает
	bv_redraw();
	if (he) {                                    // Tile::destroy -> setExplosive: взрыв следом (checkForTerrainExplosions)
		ex_quiet = 0; ex_by = 0xFF;                 // взрыв местности — ничей
		eq_n = 1; eq[0][0] = x; eq[0][1] = y; eq[0][2] = z; eq[0][3] = he;
		chain();
	}
}
