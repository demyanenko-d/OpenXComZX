// Сохранение и загрузка посреди наземного боя (bsave.c, банк 9): бой при загрузке собирается заново
// тем же путём, что при высадке (тот же ГСЧ и аргументы миссии), поверх кладётся сохранённое
// изменяемое состояние. Формат и что сохраняется — project_docs/12_game_state.md §3.2.
#ifndef BSAVE_H
#define BSAVE_H

#include <stdint.h>
#include "far.h"
#include "state.h"
#include "units.h"
#include "ui.h"
#include "game.h"

// Блок боя — в странице #09 (резерв кампании, state.h STATE_PAGES): идёт в файл слота сразу за
// страницами #06–#08, сумма слота покрывает и его
#define BS_PAGE     (STATE_PAGE + 3)
#define BS_MAGIC    0x42585A4Ful    // "OXZB"
#define BS_VERSION  3           // 2 — огонь, дым и заражённые (2026-12-10); 3 — раны и TV_MREST (2026-12-11)
#define BS_CHUNKS   4               // файлы-куски: 0..2 — клетки по BS_CHUNK, 3 — туман войны
#define BS_CHUNK    0x8000u
#define BS_FOG      3
// Слот службы BIOS для куска k слота s (файл tmp/saves/<игра>/SLOT1nn.SAV)
#define BS_SLOT(s, k) ((uint8_t)(100 + (s) * BS_CHUNKS + (k)))

typedef struct {
	uint32_t magic;
	uint8_t version, pad;
	uint16_t size;                  // байт блока (заголовок и разделы)
	uint32_t seed;                  // ГСЧ перед сборкой карты (bat_load)
	uint32_t rng;                   // ГСЧ в момент сохранения
	uint16_t a_terrain, a_deploy, a_ufo, a_craft, a_crew;   // аргументы bat_load
	uint16_t m_deploy, m_ufo, m_craft, m_crew, gen_terrain;  // миссия экрана боя (mis_*)
	uint8_t m_utype, m_race, m_crash;
	int8_t lt_world;                // тень места миссии с глобуса
	uint8_t sx, sy, sz, nunits, nsold, turn, side, sel, reserve, res_kneel;
	uint16_t bt_dep;
	uint16_t ncells;                // sx * sy * sz
	uint16_t len[BS_CHUNKS], sum[BS_CHUNKS];   // куски: длина (0 — нет) и сумма
} bs_head_t;

// Переменные экрана боя (scr_battle.c, Win1): их пишет и читает сохранение боя
extern uint8_t nunits, nsold, bt_turn, bt_side, sel, bt_reserve, bt_res_kneel, pf_page, bt_intro;
extern uint16_t gen_terrain, mis_deploy, mis_ufo, mis_craft, mis_crew;
extern uint8_t mis_utype, mis_race, mis_crash;

// st_save (save.c, банк 7): блок боя в BS_PAGE и файлы-куски слота; вернёт длину блока (0 — не
// записалось: нет службы BIOS)
uint16_t bs_save(uint8_t slot) __banked;
// bat_load (bload.c): в начале — запомнить ГСЧ и аргументы сборки или, при загрузке, подставить
// сохранённые; после генератора — клетки карты из куска
void bs_gen(bload_t *q) __banked;
void bs_cells(far_t cells) __banked;
// Экран боя после load_gen: при загрузке — наложить сохранённое (1 — было: экрану остаётся обзор
// и камера на выбранного)
uint8_t bs_post(void) __banked;
// Окно хода X-COM закрыто (NextTurnState): Ironman — автосохранение на ходе 1 и каждом 5-м
void bs_auto(uint8_t turn) __banked;
// Меню паузы боя (PauseState(OPT_BATTLESCAPE)): Ironman — без Load/Save, «Save and abandon»
uint8_t bs_pause_get(sdef_t *s, wdef_t *w) __banked;

#endif
