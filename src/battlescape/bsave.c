// Сохранение и загрузка посреди наземного боя (банк 9; project_docs/12_game_state.md §3.2).
//
// Оригинал (REF/OpenXcom/src): SavedBattleGame::save/load (Savegame/SavedBattleGame.cpp:386-479) —
// тайлы, юниты, предметы, узлы, ход; очередь состояний и обзор не сохраняются. У нас бой при
// загрузке собирается заново тем же путём, что при высадке: тот же ГСЧ перед генератором и те же
// аргументы bat_load дают ту же карту, те же номера частей и узлы, те же таблицы графики. Поверх
// сборки кладётся то, что меняется в бою и не выводится: клетки (разрушения, двери), туман войны,
// юниты, предметы, двери НЛО, память ИИ, цели миссии, итог прошлых фаз, опыт, ход. Производное
// (маска обзора, свет, листы, руки, пол, записи вида) — пересчитывается.
//
// Где живёт сохраняемое — память банков других файлов (страница:смещение ниже, таблица reg[]):
// адреса __at этих переменных менять только вместе с этой таблицей.
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "far.h"
#include "pages.h"
#include "bios.h"
#include "dbg.h"
#include "res.h"
#include "rules.h"
#include "state.h"
#include "game.h"
#include "scrdef.h"
#include "mapgen.h"
#include "loader.h"
#include "pathfind.h"
#include "units.h"
#include "bitems.h"
#include "bact.h"
#include "bfire.h"
#include "bfx.h"
#include "bview.h"
#include "vision.h"
#include "deploy.h"
#include "../map.h"
#include "bsave.h"

extern int8_t lt_world;                  // blight_s.s: в коде банка 41 (страница #0D)
#define LT_WORLD_FAR FAR(BANK41_PAGE, (uint16_t)&lt_world & 0x3FFF)

// Память банка (tools/build.ps1 ram = #BF00): что собирало текущую карту — для следующего сохранения
static uint32_t __at(0xBF00) g_seed;     // ГСЧ перед генератором (bat_load)
static uint16_t __at(0xBF04) g_arg[5];   // аргументы bat_load: террейн, развёртывание, НЛО, корабль, экипаж
static uint32_t __at(0xBF0E) g_rng;      // загрузка: ГСЧ сохранения (вернуть после сборки)

#define RNG_FAR FAR(STATE_PAGE, offsetof(state_t, rng))
#define PFP(k)  (0xF0 + (k))             // страница: рабочая боя pf_page + k

// Разделы блока: страница, смещение, длина (чётные — блок без перекосов)
typedef struct { uint8_t page; uint16_t offs, len; } bsreg_t;
static const bsreg_t reg[] = {
	{ 0x4E, 0x3880, MAX_BUNITS * sizeof(unit_t) },   // scr_battle.c units[] (банк 31, #B880)
	{ PFP(1), TL_BITEMS, BI_MAX * sizeof(bitem_t) },  // предметы боя (bitems.c)
	{ PFP(0), PF_UFOOPEN, 1 + PF_UFOMAX * 5 + 1 },    // открытые двери НЛО (doors.c)
	{ 0xED, 0x3F40, 0xB4 },                           // bai.c: ai_tss #BF40, AI_SPOT #BF68, ai_hitby #BFA4..#BFF3
	{ PG_BANK16, 0x3F00, 0x60 },                           // bthink.c: th_mode #BF00 .. th_chg #BF38..#BF5F (банк 16)
	{ BANK39_PAGE, 0x3D62, 10 },                             // bexpl.c: ex_ncrash #BD62, цели ob_* #BD63..#BD6B
	{ 0xEE, 0x3800, 0x8C },                           // bdeb.c: строки очков, DEB_ACC, мирные фаз #B800..#B88A
	{ 0xEE, 0x3900, MAX_UNITS * EXP_N },              // bact.h BA_XP: опыт бойцов (банк 37)
	{ BANK41_PAGE, 0x3F00, 2 },                              // blight.c lt_g: действующая тень миссии (+ lt_sx)
	{ BANK40_PAGE, 0x3CCE, 2 },                              // vision.c vis_fog_n: открытых клеток
	{ 0x40, 0x3800, 0x392 },                          // bsmoke.c (банк 17): огонь и дым #B800..#BB90
	{ 0x40, 0x3BA0, MAX_BUNITS },                     //   горящие юниты #BBA0..#BBC7
	{ 0x40, 0x3F00, 0x50 },                           // bspawn.c (банк 17): заражённые #BF00..#BF4F
	{ PFP(2), TV_WOUNDS, MAX_UNITS * 7 },             // bfire.h: смертельные раны и TV_MREST за ними (до 2026-12-11 раны терялись)
};
#define NREG (sizeof reg / sizeof reg[0])
#define FOG_ALL_FAR FAR(BANK40_PAGE, 0x3CCD)    // vision.c fog_all: сектора всех заново
#define DK_ST_FAR   FAR(BANK40_PAGE, 0x3943)    // vision.c dk_st: тень миссии спросить заново
#define BT_DEP_FAR  FAR(0x4E, 0x3810)    // scr_battle.c bt_dep

static far_t reg_at(const bsreg_t *r)
{
	uint8_t p = r->page;
	if (p >= 0xF0) p = (uint8_t)(pf_page + (p - 0xF0));
	return FAR(p, r->offs);
}

// Дальняя память в дальнюю через стек (DMA far_copy требует чётных адресов и длины)
static void xcopy(far_t d, far_t s, uint16_t n)
{
	uint8_t b[128];
	while (n) {
		uint16_t k = n > sizeof b ? sizeof b : n;
		far_read(s, b, k);
		far_write(d, b, k);
		s += k; d += k; n -= k;
	}
}

// Сумма куска — как у слота (save.c): s = rol16(s) + b, начальное #5A5A
static uint16_t fsum(far_t p, uint16_t n)
{
	uint8_t b[64];
	uint16_t s = 0x5A5A;
	while (n) {
		uint16_t k = n > sizeof b ? sizeof b : n;
		far_read(p, b, k);
		for (uint8_t i = 0; i < (uint8_t)k; i++) s = (uint16_t)((s << 1) | (s >> 15)) + b[i];
		p += k; n -= k;
	}
	return s;
}

// Листы брони пришельцев и мирных — по юнитам в их порядке (как грузила расстановка): вторая фаза
// миссии при сборке с нуля могла расставить других. Тот же список — ничего не делать
static void resheet(uint8_t n)
{
	rtab_t t;
	unit_t u;
	uint16_t want[ASH_MAX], have[ASH_MAX];
	uint8_t nw = 0;
	if (!rtab_open(RES_RULE_ARMORS, &t)) return;
	for (uint8_t pass = 0; pass < 2; pass++) {
		for (uint8_t i = 0; i < n; i++) {
			far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
			if (u.type == 0xFFFF || u.armor_rule >= t.n) continue;
			uint16_t res = rtab_word(&t, u.armor_rule, offsetof(r_armors_t, sheet));
			if (pass) {
				u.sheet = aliens_sheet(pf_page, res, u.armor_rule, u.size);
				far_write(UNITS_FAR + (uint16_t)i * sizeof u + offsetof(unit_t, sheet), &u.sheet, 1);
				continue;
			}
			uint8_t k = 0;
			while (k < nw && want[k] != res) k++;
			if (k == nw && res && nw < ASH_MAX) want[nw++] = res;
		}
		if (!pass) {
			if (aliens_sheets(have) == nw && !memcmp(want, have, (uint16_t)nw * 2)) return;
			aliens_free();
		}
	}
}

static void head(bs_head_t *h)
{
	far_read(FAR(BS_PAGE, 0), h, sizeof *h);
}

// Кусок k загружаемого слота в память: 1 — прочитан целиком и сумма сошлась
static uint8_t rd(const bs_head_t *h, uint8_t k, far_t dst)
{
	uint16_t got = 0, len = h->len[k];
	uint8_t s = st_bslot;
	if (bios_file(BIOS_READ, BS_SLOT(s - 1, k), dst, len, &got) == BIOS_OK && got == len && fsum(dst, len) == h->sum[k])
		return 1;
	dbg_puts("bsave: chunk bad ");
	dbg_dec(k);
	dbg_puts("\n");
	return 0;
}

uint16_t bs_save(uint8_t slot) __banked
{
	bs_head_t h;
	memset(&h, 0, sizeof h);
	h.magic = BS_MAGIC;
	h.version = BS_VERSION;
	h.seed = g_seed;
	memcpy(&h.a_terrain, g_arg, sizeof g_arg);
	far_read(RNG_FAR, &h.rng, 4);
	h.m_deploy = mis_deploy; h.m_ufo = mis_ufo; h.m_craft = mis_craft; h.m_crew = mis_crew;
	h.gen_terrain = gen_terrain;
	h.m_utype = mis_utype; h.m_race = mis_race; h.m_crash = mis_crash;
	h.lt_world = (int8_t)far_byte(LT_WORLD_FAR);
	h.sx = (uint8_t)mapgen_sx(); h.sy = (uint8_t)mapgen_sy(); h.sz = mapgen_sz();
	h.ncells = (uint16_t)h.sx * h.sy * h.sz;
	h.nunits = nunits; h.nsold = nsold; h.turn = bt_turn; h.side = bt_side; h.sel = sel;
	h.reserve = bt_reserve; h.res_kneel = bt_res_kneel;
	h.bt_dep = far_word(BT_DEP_FAR);
	// Куски: клетки (4 байта на клетку) по 32 КБ и туман войны — отдельными файлами службы BIOS
	far_t src[BS_CHUNKS];
	far_t cells = mapgen_cells();
	uint32_t left = (uint32_t)h.ncells * 4;
	for (uint8_t k = 0; k < BS_FOG; k++) {
		src[k] = cells + (uint32_t)k * BS_CHUNK;
		h.len[k] = left > BS_CHUNK ? BS_CHUNK : (uint16_t)left;
		left -= h.len[k];
	}
	uint8_t fp = vis_fog_page();
	src[BS_FOG] = FAR(fp, 0);
	h.len[BS_FOG] = fp != PG_NONE ? h.ncells : 0;
	for (uint8_t k = 0; k < BS_CHUNKS; k++) {
		uint16_t n = h.len[k];
		if (!n) continue;
		h.sum[k] = fsum(src[k], n);
		if (bios_file(BIOS_WRITE, BS_SLOT(slot, k), src[k], n, 0) != BIOS_OK) return 0;   // нет службы
	}
	// Разделы — подряд за заголовком
	far_t o = FAR(BS_PAGE, sizeof h);
	for (uint8_t i = 0; i < NREG; i++) {
		xcopy(o, reg_at(&reg[i]), reg[i].len);
		o += reg[i].len;
	}
	h.size = (uint16_t)(o - FAR(BS_PAGE, 0));
	far_write(FAR(BS_PAGE, 0), &h, sizeof h);
	return h.size;
}

void bs_gen(bload_t *q) __banked
{
	bs_head_t h;
	if (st_bslot) {
		head(&h);
		if (h.magic != BS_MAGIC || h.version != BS_VERSION) st_bslot = 0;   // не наш блок — бой с нуля
	}
	if (!st_bslot) {                     // сборка с нуля: запомнить, чем собирали
		far_read(RNG_FAR, &g_seed, 4);
		g_arg[0] = q->terrain; g_arg[1] = q->deploy; g_arg[2] = q->ufo; g_arg[3] = q->craft; g_arg[4] = q->crew;
		return;
	}
	// Загрузка: та же сборка — ГСЧ и аргументы сохранения; взрывы крушения уже в клетках
	q->terrain = h.a_terrain; q->deploy = h.a_deploy; q->ufo = h.a_ufo; q->craft = h.a_craft; q->crew = h.a_crew;
	mis_deploy = h.m_deploy; mis_ufo = h.m_ufo; mis_craft = h.m_craft; mis_crew = h.m_crew;
	gen_terrain = h.gen_terrain;
	mis_utype = h.m_utype; mis_race = h.m_race;
	mis_crash = 0;
	bt_intro = 0;                        // без брифинга, инвентаря и окна хода
	far_write(LT_WORLD_FAR, &h.lt_world, 1);
	g_seed = h.seed;
	memcpy(g_arg, &h.a_terrain, sizeof g_arg);
	g_rng = h.rng;
	far_write(RNG_FAR, &h.seed, 4);
}

void bs_cells(far_t cells) __banked
{
	bs_head_t h;
	if (!st_bslot) return;
	head(&h);
	if (h.sx != (uint8_t)mapgen_sx() || h.sy != (uint8_t)mapgen_sy() || h.sz != mapgen_sz()) {
		dbg_puts("bsave: map differs\n");    // собралась другая карта — бой с нуля
		st_bslot = 0;
		far_write(RNG_FAR, &g_rng, 4);
		return;
	}
	for (uint8_t k = 0; k < BS_FOG; k++)
		if (h.len[k]) rd(&h, k, cells + (uint32_t)k * BS_CHUNK);
}

uint8_t bs_post(void) __banked
{
	bs_head_t h;
	if (!st_bslot) return 0;
	head(&h);
	uint8_t fp = vis_fog_page();
	if (h.len[BS_FOG] && fp != PG_NONE) rd(&h, BS_FOG, FAR(fp, 0));
	far_t o = FAR(BS_PAGE, sizeof h);
	for (uint8_t i = 0; i < NREG; i++) {
		xcopy(reg_at(&reg[i]), o, reg[i].len);
		o += reg[i].len;
	}
	nunits = h.nunits; nsold = h.nsold; bt_turn = h.turn; bt_side = h.side; sel = h.sel;
	bt_reserve = h.reserve; bt_res_kneel = h.res_kneel;
	far_write(BT_DEP_FAR, &h.bt_dep, 2);
	far_fill(FOG_ALL_FAR, 1, 1);
	far_fill(DK_ST_FAR, 0, 1);
	// Листы брони пришельцев — по юнитам (вторая фаза: расстановка при сборке могла выйти другой)
	resheet(nunits);
	// Предметы: занятые записи, руки, пули, пол
	{
		far_t tb = FAR(pf_page + 1, TL_BITEMS);
		uint8_t last = 0;
		for (uint16_t i = 0; i < BI_MAX; i++)
			if (far_byte(tb + i * sizeof(bitem_t)) != BI_NONE) last = (uint8_t)(i < 255 ? i + 1 : 255);
		bi_used(last);
	}
	bi_hands(pf_page, nunits);
	fx_build(pf_page, nunits);
	fl_rebuild(pf_page);
	// Записи юнитов виду (как ru_put экрана боя)
	uint8_t s = sel, nu = nunits;        // сравнения — с копиями (SDCC 4.5)
	for (uint8_t i = 0; i < nu; i++) {
		unit_t u;
		runit_t r;
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		r.x = u.x; r.y = u.y; r.z = u.z; r.dir = u.dir;
		r.flags = (u.alive && u.seen && (u.sheet || u.type == 0xFFFF) ? RU_ALIVE : 0)
			| (u.kneel ? RU_KNEEL : 0) | (u.size > 1 ? RU_BIG : 0);
		r.sheet = u.sheet;
		r.pad[0] = r.pad[1] = 0;
		far_write(FAR(pf_page + 1, TL_RUNITS) + (uint16_t)i * sizeof r, &r, sizeof r);
		if (i == s) bv_set_level(u.z, 0);   // камера — этаж выбранного (Camera::centerOnPosition)
	}
	bv_sync(nunits);
	far_write(RNG_FAR, &h.rng, 4);
	st_bslot = 0;
	return 1;
}

void bs_auto(uint8_t turn) __banked
{
	if (turn != 1 && turn % 5) return;   // Options::autosaveFrequency = 5
	uint8_t old = pg_map3(STATE_PAGE);
	st_ironsave();                       // только Ironman, в его слот
	pg_map3(old);
}

// PauseState(OPT_BATTLESCAPE) (Menu/PauseState.cpp:45-123): окно 216x160 в (52, 20), всё цветом
// mainMenu.battlescapeTheme с контрастом, фон TAC00.SCR (applyBattlescapeTheme)
static const wdef_t w_bpause[] = {
	WINP(52, 20, 216, 160, UI_EL_BATTLESCAPETHEME, POPB),
	BTN(70, 52, 180, 18, UI_EL_BATTLESCAPETHEME, STR_LOAD_GAME, A_PUSH, SCR_LOAD, 0),
	BTN(70, 74, 180, 18, UI_EL_BATTLESCAPETHEME, STR_SAVE_GAME, A_PUSH, SCR_SAVE, 0),
	BTN(70, 96, 180, 18, UI_EL_BATTLESCAPETHEME, STR_ABANDON_GAME, A_PUSH, SCR_ABANDON, 0),
	BTN(70, 122, 180, 18, UI_EL_BATTLESCAPETHEME, STR_GAME_OPTIONS, A_PUSH, SCR_OPTIONS, 0),
	BTN(70, 150, 180, 18, UI_EL_BATTLESCAPETHEME, STR_CANCEL_UC, A_POP, 0, ESC),
	TXT(57, 32, 206, 17, UI_EL_BATTLESCAPETHEME, STR_OPTIONS_UC, BIG | TC),
};
static const scr_t tab_pause = SCR(SCR_BATTLE_PAUSE, UI_SCR_MAINMENU, RES_PAL_BATTLESCAPE, RES_TAC00_SCR, SF_POPUP | SF_RAWPAL | SF_CONTRAST, w_bpause);

uint8_t bs_pause_get(sdef_t *s, wdef_t *w) __banked
{
	scr_find(&tab_pause, 1, SCR_BATTLE_PAUSE, s, w);
	if (ctx.in_game && ST->ironman) {    // Ironman: без Load/Save, «Save and abandon» (:117-122)
		w[1].type = w[2].type = 0;
		w[1].key = w[2].key = 0;
		w[3].str = STR_SAVE_AND_ABANDON_GAME;
	}
	return 1;
}
