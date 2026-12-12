// Расстановка пришельцев на карте миссии (банк 34): порт
// BattlescapeGenerator::deployAliens / addAlien (REF/OpenXcom/src/Battlescape/BattlescapeGenerator.cpp:1045,
// :1178) и SavedBattleGame::getSpawnNode (REF/OpenXcom/src/Savegame/SavedBattleGame.cpp:1245).
//
// Состав — запись alienDeployments: по рангу alienRank число lowQty..highQty (по сложности) + dQty
// и extraQty случайно, доля снаружи НЛО percentageOutsideUfo; кто это — член расы с этим рангом
// (alienRaces.members), его характеристики — units и броня armors. Место — узел маршрута RMP
// (mapgen.h bnode_t): ранги узлов перебираются по таблице Node::nodeRank, среди подходящих
// берутся узлы с наибольшим priority и из них — случайный. Предметы (itemSets) — со стрельбой.
#include <stdint.h>
#include <string.h>
#include "memmap.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "far.h"
#include "pages.h"
#include "game.h"
#include "state.h"
#include "dbg.h"
#include "mapgen.h"
#include "units.h"
#include "doors.h"
#include "loader.h"
#include "deploy.h"
#include "bsprite.h"
#include "str_ids.h"
#include "sfx.h"

// Node::nodeRank (REF/OpenXcom/src/Savegame/Node.cpp:57): в каком порядке ранг пришельца ищет ранги
// узлов; 0 — разведчик (снаружи НЛО) — запасной у всех
static const uint8_t node_rank[8][7] = {
	{ 4, 3, 5, 8, 7, 2, 0 }, { 4, 3, 5, 8, 7, 2, 0 }, { 5, 4, 3, 2, 7, 8, 0 }, { 7, 6, 2, 8, 3, 4, 0 },
	{ 3, 4, 5, 2, 7, 8, 0 }, { 2, 5, 3, 4, 6, 8, 0 }, { 2, 5, 3, 4, 6, 8, 0 }, { 2, 5, 3, 4, 6, 8, 0 },
};
#define NT_FLYING 0x01                   // Node::TYPE_FLYING: только летающим
#define NT_SMALL  0x02                   // Node::TYPE_SMALL: только размером в клетку

// Рост характеристик пришельцев по сложности (difficulty.rul statGrowthMultipliers — проценты на
// единицу difficultyCoefficient) и множитель меткости и брони (aimAndArmorMultipliers, в сотых):
// REF/OpenXcom/bin/standard/xcom1/difficulty.rul и xcom2/difficulty.rul. В правилах движка их пока
// нет (14_todo) — берутся по игре. Порядок — как в rstats_t.
static const uint8_t growth_ufo[11] = { 4, 4, 0, 0, 6, 6, 0, 2, 4, 4, 4 };
static const uint8_t growth_tftd[11] = { 8, 8, 0, 0, 6, 6, 0, 4, 4, 4, 8 };
static const uint8_t aim_ufo[5] = { 50, 100, 100, 100, 100 };
static const uint8_t aim_tftd[5] = { 40, 70, 100, 110, 120 };

// Узлы, пригодные для появления (priority > 0), — в память банка: перебор по дальней памяти на
// каждого пришельца и каждый ранг стоил бы секунды
typedef struct { uint8_t x, y, z, type, rank, priority; uint16_t idx; } snode_t;
#define SN_MAX 256
// Память банка (build.ps1 ram = #A000): юниты миссии (отряд — копия из рабочей страницы),
// узлы появления, состояние расстановки и листы брони
static unit_t __at(0xA000) du[MAX_BUNITS];   // до #A780
static snode_t __at(0xA800) sn[SN_MAX];      // до #B000
static adep_t __at(0xB000) adq;
static uint16_t nsn;

static uint8_t cell_free(const unit_t *u, uint8_t n, uint8_t x, uint8_t y, uint8_t z, uint8_t size)
{
	for (uint8_t i = 0; i < n; i++) {
		const unit_t *v = &u[i];
		if (!v->alive || v->z != z) continue;
		uint8_t vs = v->size;
		// клетки пересекаются: квадраты [x, x + size) и [v->x, v->x + vs)
		if (x + size > v->x && v->x + vs > x && y + size > v->y && v->y + vs > y) return 0;
	}
	return 1;
}

// SavedBattleGame::getSpawnNode: узел ранга rank с наибольшим priority, свободный
static int16_t spawn_node(const unit_t *u, uint8_t n, uint8_t rank, uint8_t size, uint8_t fly,
			  uint8_t sx, uint8_t sy)
{
	uint8_t best = 0;
	uint16_t cnt = 0;
	for (uint16_t i = 0; i < nsn; i++) {
		const snode_t *s = &sn[i];
		if (s->rank != rank || ((s->type & NT_SMALL) && size != 1) || ((s->type & NT_FLYING) && !fly)) continue;
		if (s->x + size > sx || s->y + size > sy || !cell_free(u, n, s->x, s->y, s->z, size)) continue;
		if (s->priority > best) { best = s->priority; cnt = 0; }
		if (s->priority == best) cnt++;
	}
	if (!cnt) return -1;
	uint16_t k = rng_next() % cnt;
	for (uint16_t i = 0; i < nsn; i++) {
		const snode_t *s = &sn[i];
		if (s->rank != rank || s->priority != best || ((s->type & NT_SMALL) && size != 1) || ((s->type & NT_FLYING) && !fly)) continue;
		if (s->x + size > sx || s->y + size > sy || !cell_free(u, n, s->x, s->y, s->z, size)) continue;
		if (!k--) return (int16_t)i;
	}
	return -1;
}

// Лист брони: уже загружен — его номер, иначе загрузить (до ASH_MAX): собранные кадры или лист
// частей для юнита с оружием в руках (bsprite.c us_sheet)
static uint8_t sheet_of(adep_t *q, uint16_t res, uint16_t armor, uint8_t size)
{
	for (uint8_t s = 0; s < q->nsh; s++)
		if (q->shres[s] == res) return (uint8_t)(s + 1);
	if (!res || q->nsh >= ASH_MAX) return 0;
	uint8_t s = q->nsh;
	// страницы — через стек: память банка 34 (q) на время вызова банка 20 не видна
	uint8_t pg = PG_NONE, np = 0;
	uint8_t ok = us_sheet(q->page, (uint8_t)(s + 1), res, armor, size, &pg, &np);
	q->shp[s] = pg; q->shn[s] = np;
	if (!ok) { if (pg != PG_NONE) pg_free(pg, np); return 0; }
	q->shres[s] = res;
	q->nsh++;
	return (uint8_t)(s + 1);
}

void aliens_reset(void) __banked
{
	adq.nsh = 0;                         // память банка при старте не обнулена (aliens_free)
}

// Загрузка боя (bsave.c): загруженные листы брони (ресурсы по порядку) — в res, вернёт их число;
// лист ещё одного юнита (как при расстановке) — его номер
uint8_t aliens_sheets(uint16_t *res) __banked
{
	memcpy(res, adq.shres, (uint16_t)adq.nsh * 2);
	return adq.nsh;
}

uint8_t aliens_sheet(uint8_t page, uint16_t res, uint16_t armor, uint8_t size) __banked
{
	adq.page = page;
	return sheet_of(&adq, res, armor, size);
}

// Новый пришелец вида type посреди боя (SavedBattleGame::convertUnit: BattleUnit с поправкой сложности):
// характеристики в *a, вернёт ресурс листа брони (bspawn.c)
static uint16_t alien_make(unit_t *a, uint16_t type, uint8_t rank, uint8_t diff, uint8_t coef);

uint16_t aliens_make(unit_t *a, uint16_t type) __banked
{
	uint8_t diff = ST->difficulty;
	if (diff > 4) diff = 4;
	return alien_make(a, type, 0, diff, gv.diff_coef[diff]);
}

uint16_t units_make(unit_t *a, uint16_t type) __banked
{
	return alien_make(a, type, 0, 0xFF, 0);
}

void aliens_free(void) __banked
{
	adep_t *q = &adq;
	for (uint8_t s = 0; s < q->nsh; s++)
		if (q->shp[s] != PG_NONE) pg_free(q->shp[s], q->shn[s]);
	q->nsh = 0;
}

// Пришелец: характеристики units + armors, поправка по сложности (BattleUnit::adjustStats).
// Вернёт ресурс собранного листа его брони (0 — нет)
static uint16_t alien_make(unit_t *a, uint16_t type, uint8_t rank, uint8_t diff, uint8_t coef)
{
	rtab_t t;
	r_units_t ur;
	r_armors_t ar;
	memset(a, 0, sizeof *a);
	a->type = type; a->rank = rank; a->faction = FACTION_HOSTILE;
	a->node = 0xFFFF;
	a->sol = 0xFF;
	a->hand = 1;                             // активная рука — правая (BattleUnit: STR_RIGHT_HAND)
	a->alive = 1; a->size = 1;
	uint16_t sheet = 0;
	if (!rtab_open(RES_RULE_UNITS, &t) || type >= t.n) return 0;
	rtab_get(&t, type, &ur);
	uint8_t st[11];
	memcpy(st, &ur.stats, 11);
	if (rtab_open(RES_RULE_ARMORS, &t) && ur.armor < t.n) {
		rtab_get(&t, ur.armor, &ar);
		const uint8_t *as = (const uint8_t *)&ar.stats;   // броня тоже меняет характеристики
		for (uint8_t i = 0; i < 11; i++) st[i] += as[i];
		a->armor[0] = ar.front_armor; a->armor[1] = a->armor[2] = ar.side_armor;
		a->armor[3] = ar.rear_armor; a->armor[4] = ar.under_armor;
		a->size = ar.size ? ar.size : 1;
		a->fly = ar.movement_type == 1;
		sheet = ar.sheet;
	}
	if (diff != 0xFF) {                      // мирным — без поправки (adjustStats — только addAlien)
		const uint8_t *g = res_game() == 2 ? growth_tftd : growth_ufo;
		const uint8_t *m = res_game() == 2 ? aim_tftd : aim_ufo;
		for (uint8_t i = 0; i < 11; i++) st[i] += (uint8_t)((uint16_t)g[i] * coef * st[i] / 100);
		st[5] = (uint8_t)((uint16_t)st[5] * m[diff] / 100);                  // firing
		for (uint8_t i = 0; i < 5; i++) a->armor[i] = (uint8_t)((uint16_t)a->armor[i] * m[diff] / 100);
	}
	a->tu = a->tu_max = st[0];
	a->en = a->en_max = st[1];
	a->hp = a->hp_max = st[2];
	a->bravery = st[3]; a->reactions = st[4]; a->firing = st[5]; a->throwing = st[6];
	a->strength = st[7]; a->psi_str = st[8]; a->psi_skill = st[9]; a->melee = st[10];
	a->mor = 100;
	a->en_rec = ur.energy_recovery;
	a->h_stand = ur.stand_height; a->h_kneel = ur.kneel_height; a->h_float = ur.float_height;
	a->armor_rule = ur.armor;
	return sheet;
}

// Отряд в следующей фазе (BattlescapeGenerator::nextStage :443-479): живой боец — на узел ранга
// NR_XCOM (1), нет узла — рядом с уже поставленным (placeUnitNearFriend: у нас — свободная
// соседняя клетка первого, без проверки стен); оглушённый — телом в клетку первого (его несли на
// себе: takeToNextStage -> _craftInventoryTile); погибший остаётся вне карты. Записи — в TL_UNITS
static void stage_crew(unit_t *u, uint8_t nsold, uint8_t sx, uint8_t sy)
{
	static const int8_t ddx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 }, ddy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
	uint8_t f = 0xFF;                        // первый поставленный
	for (uint8_t i = 0; i < nsold; i++) u[i].z = 0xFF;   // ещё не на карте: cell_free их не видит
	for (uint8_t i = 0; i < nsold; i++) {
		unit_t *a = &u[i];
		if (!a->alive) continue;
		int16_t s = spawn_node(u, nsold, 1, 1, 0, sx, sy);
		if (s >= 0) { a->x = sn[s].x; a->y = sn[s].y; a->z = sn[s].z; }
		else if (f != 0xFF) {
			const unit_t *g = &u[f];
			a->x = g->x; a->y = g->y; a->z = g->z;   // некуда — в его клетку
			for (uint8_t k = 0; k < 8; k++) {
				int16_t x = (int16_t)g->x + ddx[k], y = (int16_t)g->y + ddy[k];
				if (x < 0 || y < 0 || x >= sx || y >= sy || !cell_free(u, nsold, (uint8_t)x, (uint8_t)y, g->z, 1)) continue;
				a->x = (uint8_t)x; a->y = (uint8_t)y;
				break;
			}
		} else { a->x = a->y = 0; a->z = 0; }
		if (f == 0xFF) f = i;
	}
	for (uint8_t i = 0; i < nsold; i++) {    // оглушённые — к первому, погибшие — вне карты (этаж 0)
		unit_t *a = &u[i];
		if (a->z != 0xFF) continue;
		if (a->hp && f != 0xFF) { a->x = u[f].x; a->y = u[f].y; a->z = u[f].z; }
		else a->z = 0;
	}
}

uint8_t aliens_deploy(const adreq_t *r, uint8_t nsold, uint8_t sx, uint8_t sy) __banked
{
	adep_t *q = &adq;
	unit_t *u = du;
	// юнитов миссии — до MAX_BUNITS, пришельцев и мирных — сколько помещается в TV_AUNITS
	// (колония TFTD — 34 пришельца при шести бойцах)
	uint8_t n = nsold, max = nsold + TL_AMAX < MAX_BUNITS ? nsold + TL_AMAX : MAX_BUNITS;
	q->deploy = r->deploy; q->race = r->race; q->ufo = r->ufo; q->page = r->page;
	far_read(FAR(q->page + 1, TL_UNITS), du, (uint16_t)nsold * sizeof(unit_t));   // отряд: занятые клетки
	rtab_t t;
	r_alienDeployments_t d;
	uint8_t diff = ST->difficulty;
	if (diff > 4) diff = 4;
	uint8_t coef = gv.diff_coef[diff];       // difficultyCoefficient (difficulty.rul)
	if (!rtab_open(RES_RULE_ALIENDEPLOYMENTS, &t) || !t.n) return 0;
	uint16_t dep = q->deploy < t.n ? q->deploy : 0;
	rtab_get(&t, dep, &d);
	uint16_t race = d.race != RNONE ? d.race : q->race != 0xFFFF ? q->race : 0;
	int16_t data[6 * 12];
	uint8_t nd = (uint8_t)(d.data.n / 6);
	if (nd > 12) nd = 12;
	if (nd) rtab_tail(&t, d.data.off, data, (uint16_t)nd * 12);
	uint16_t members[8];
	uint8_t nm = 0;
	if (rtab_open(RES_RULE_ALIENRACES, &t) && race < t.n) {
		r_alienRaces_t rr;
		rtab_get(&t, race, &rr);
		if (bat_depth() && rr.underwater < t.n) rtab_get(&t, rr.underwater, &rr);   // под водой — _UNDERWATER (:1053)
		nm = rr.members.n > 8 ? 8 : rr.members.n;
		if (nm) rtab_tail(&t, rr.members.off, members, (uint16_t)nm * 2);
	}
	// узлы появления — в память банка
	far_t np;
	uint16_t nn = mapgen_nodes(&np);
	nsn = 0;
	for (uint16_t i = 0; i < nn && nsn < SN_MAX; i++) {
		bnode_t b;
		far_read(np + (uint32_t)i * sizeof b, &b, sizeof b);
		if (b.x == 0xFF || !b.priority) continue;
		snode_t *s = &sn[nsn++];
		s->x = b.x; s->y = b.y; s->z = b.z; s->type = b.type; s->rank = b.rank; s->priority = b.priority;
		s->idx = i;
	}
	// оборона базы — отряд тоже на узлы ранга NR_XCOM (addXCOMUnit :946-959; без узла — у первого,
	// как в nextStage: оригинал такого бойца не ставит вовсе)
	uint8_t crew = r->stage || d.name == STR_BASE_DEFENSE;
	if (crew) stage_crew(u, nsold, sx, sy);
	dbg_puts("aliens: deploy "); dbg_dec(dep); dbg_puts(" race "); dbg_dec(race);
	dbg_puts(" nodes "); dbg_dec(nn); dbg_puts(" spawn "); dbg_dec(nsn);
	uint8_t n0 = n;
	res_t il;                                    // alienItemLevels: месяцев, по 10 уровней
	uint8_t nil = res_find(RES_ITEMLEVELS, &il) ? far_byte(il.phys) : 0, mon = 0;
	{
		int16_t mp = ST->months;
		if (mp > 0) mon = mp >= nil ? (nil ? nil - 1 : 0) : (uint8_t)mp;
	}
	for (uint8_t e = 0; e < nd; e++) {
		const int16_t *r = data + e * 6;
		uint8_t rank = (uint8_t)r[0] > 7 ? 7 : (uint8_t)r[0];
		if (rank >= nm || members[rank] == RNONE) continue;
		uint8_t low = (uint8_t)r[1], high = (uint8_t)r[2], dq = (uint8_t)r[3], ex = (uint8_t)r[4];
		uint8_t delta = (uint8_t)rng_range(0, dq), qty;
		if (diff < 2) qty = low + delta;                         // DIFF_VETERAN
		else if (diff < 4) qty = low + (high - low) / 2 + delta; // DIFF_SUPERHUMAN
		else qty = high + delta;
		qty += (uint8_t)rng_range(0, ex);
		for (uint8_t k = 0; k < qty && n < max; k++) {
			uint8_t outside = (uint8_t)(rng_next() % 100) < (uint8_t)r[5] && q->ufo;
			unit_t *a = &u[n];
			uint16_t res = alien_make(a, members[rank], rank, diff, coef);
			int16_t s = -1;
			for (uint8_t i = 0; i < 7 && s < 0; i++)
				s = spawn_node(u, n, outside ? 0 : node_rank[rank][i], a->size, a->fly, sx, sy);
			if (s < 0) continue;                 // узла нет — пришельца нет (как в оригинале)
			const snode_t *p = &sn[s];
			a->x = p->x; a->y = p->y; a->z = p->z; a->node = p->idx;
			// лицом к кораблю, если он близко и повезло (20 % на единицу сложности), иначе — куда
			// попало (faceWindow — к окну — пока нет)
			int16_t cx = (int16_t)u[0].x - a->x, cy = (int16_t)u[0].y - a->y;
			if (n0 && cx * cx + cy * cy <= 400 && rng_percent((uint8_t)(20 * coef))) a->dir = dir_to(cx, cy);
			else a->dir = (uint8_t)(rng_next() & 7);
			a->sheet = sheet_of(q, res, a->armor_rule, a->size);
			a->dset = e;                       // предметы — itemSets этой записи (bequip.c)
			a->ilevel = nil ? far_byte(il.phys + 1 + mon * 10 + rng_range(0, 9)) : 0;
			a->seen = 0;                         // виден, когда его заметит отряд (vision.c)
			n++;
		}
	}
	dbg_puts(" aliens "); dbg_dec(n - n0);
	// Мирные жители (deployCivilians, BattlescapeGenerator.cpp:1836; addCivilian :1251): от половины
	// до civilians развёртывания, тип — случайный из civilianTypes террейна, узел — ранга 0, лицом
	// куда попало; узла нет — жителя нет (запасного места placeUnitNearFriend пока нет).
	// Характеристики — без поправки сложности, предметы — только встроенные (dset #FF)
	if (d.civilians) {
		res_t cr;
		uint16_t civ[4];
		uint8_t ct = 0;
		if (res_find(RES_CIVTYPES, &cr) && r->terrain < far_byte(cr.phys)) {
			far_t p = cr.phys + 1 + r->terrain * 9;
			ct = far_byte(p);
			far_read(p + 1, civ, 8);
		}
		uint8_t num = ct ? (uint8_t)rng_range(d.civilians / 2, d.civilians) : 0, nc = n;		for (uint8_t k = 0; k < num && n < max; k++) {
			unit_t *a = &u[n];
			uint16_t res = alien_make(a, civ[rng_range(0, ct - 1)], 0, 0xFF, 0);
			a->faction = FACTION_NEUTRAL;
			int16_t s = spawn_node(u, n, 0, a->size, a->fly, sx, sy);
			if (s < 0) continue;
			const snode_t *p = &sn[s];
			a->x = p->x; a->y = p->y; a->z = p->z; a->node = p->idx;
			a->dir = (uint8_t)rng_range(0, 7);
			a->sheet = sheet_of(q, res, a->armor_rule, a->size);
			a->dset = 0xFF;
			a->ilevel = nil ? far_byte(il.phys + 1 + mon * 10 + rng_range(0, 9)) : 0;
			a->seen = 0;
			n++;
		}
		dbg_puts(" civilians "); dbg_dec(n - nc); dbg_puts(" of "); dbg_dec(num);
	}
	dbg_puts("\n");
	if (n > n0) far_write(FAR(q->page + 2, TV_AUNITS), du + n0, (uint16_t)(n - n0) * sizeof(unit_t));
	if (crew) far_write(FAR(q->page + 1, TL_UNITS), du, (uint16_t)nsold * sizeof(unit_t));   // отряд на новых местах
	far_write(FAR(q->page + 1, TL_ADEP), &dep, 2);
	n0 = n - n0;
	far_write(FAR(q->page + 1, TL_ANUM), &n0, 1);
	return n0;
}
