// Экран наземного боя: события, панель и логика бойцов (банк 31). Рисует вид — bview.c (банк 28):
// экран говорит ему, что изменилось, а юнитов передаёт записями runit_t (bview.h).
//
// Управление: левая кнопка — идти в клетку (по своему бойцу — выбрать его), правая —
// развернуться туда и открыть дверь (как поворот в оригинале: UnitTurnBState открывает
// дверь, к которой повернулся боец); N — следующий боец, Shift+N — предыдущий (в оригинале
// TAB и SHIFT); стрелки — камера, Q/A — этаж, G — пересобрать карту, ESC — выход.
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "memmap.h"
#include "res.h"
#include "res_ids.h"
#include "ui.h"
#include "input.h"
#include "far.h"
#include "pages.h"
#include "scrdef.h"
#include "dbg.h"
#include "pathfind.h"
#include "globe.h"
#include "music.h"
#include "units.h"
#include "bhwp.h"
#include "doors.h"
#include "loader.h"
#include "bview.h"
#include "bbreath.h"
#include "deploy.h"
#include "vision.h"
#include "rules.h"
#include "text.h"
#include "gfx.h"
#include "bitems.h"
#include "bhud.h"
#include "bspr.h"
#include "bmenu.h"
#include "state.h"
#include "bstats.h"
#include "bfire.h"
#include "bfx.h"
#include "bact.h"
#include "bai.h"
#include "bdeb.h"
#include "game.h"
#include "bgren.h"
#include "bexpl.h"
#include "bproj.h"
#include "bstage.h"
#include "bmedi.h"
#include "bpsi.h"
#include "blight.h"
#include "bsave.h"

#define VIEW_H     144               // окно карты; ниже — панель ICONS (56 строк)

uint16_t gen_terrain;             // какой террейн пробует генератор (клавиша G)
// Параметры миссии, которые приносит геоскейп (bat_mission): развёртывание, карта НЛО,
// карта корабля отряда (всё — номера записей террейнов) и сам корабль в пуле кампании —
// от него берётся экипаж. #FFFF — «не задано»: бой отладочный, всё по умолчанию.
uint16_t mis_deploy = 0xFFFF, mis_ufo = 0xFFFF, mis_craft = 0xFFFF, mis_crew = 0xFFFF;
// Пришельцы: тип НЛО (ufos, #FF — миссия без НЛО) — по нему развёртывание с его составом, раса
uint8_t mis_utype = 0xFF, mis_race = 0xFF;
uint8_t mis_crash;                // НЛО сбит (_DATA — нули: отладочный бой — не сбит)
static uint8_t m_sx, m_sy, m_sz;
static uint8_t m_cx, m_cy, m_cw, m_cl, m_cbase;   // корабль отряда: прямоугольник, его первая часть
static far_t cells;                  // начало клеток карты
uint8_t bt_live;                     // бой собран (сохранение пишет и его: bsave.c, окна в теме боя)
static uint8_t gen_mode;             // 1 — показывается сгенерированная карта

// Юниты миссии (unit_t, units.h) — в памяти банка (build.ps1 ram); вид получает их записями
// runit_t через рабочую страницу (ru_put, bv_sync)
static unit_t __at(0xB880) units[MAX_BUNITS];   // до конца страницы
// сохранение боя (bsave.c reg[]) копирует эту память по адресу — двигать только вместе с ним
uint8_t nunits;
uint8_t nsold;                    // бойцы X-COM — первые nsold юнитов, дальше пришельцы
uint8_t bt_turn = 1, bt_side;     // номер хода и чей ход (FACTION_*)
uint8_t bt_reserve, bt_res_kneel; // резерв времени (RES_*) и «на колено» — BattlescapeGame
static uint8_t bt_action, bt_action_tu, bt_hand;   // выбранное действие, его цена и рука
static uint8_t bt_acc, bt_aim;                     // меткость действия; ждём клетку-цель (прицел)
static void next_turn_close(void);       // окно хода (ниже)
static uint8_t reserve_ok(uint8_t i, uint8_t cost);   // резерв времени (ниже)
static void do_kneel(void);
static void ai_ctx(aictx_t *c);           // миссия для ИИ (ниже)
static void side_prepare(uint8_t side);   // начало хода стороны (ниже)
uint8_t sel;                      // выбранный боец (панель показывает его состояние)
#define KNEEL_TU_DOWN  4                 // цена приседания и вставания (BattlescapeGame::kneel)
#define KNEEL_TU_UP    8
extern volatile uint16_t frames;         // crt0.s
// Рабочая страница боя: массивы поиска пути, свойства частей и таблицы графики миссии
uint8_t pf_page = PG_NONE;
// Память банка 31 (tools/build.ps1 ram = #B800; Win1 полон): только для кода этого банка
// Паника (bact2.c ba_panic): кто запаниковал в начале хода — окна по очереди (handlePanickingUnit)
static uint8_t __at(0xB800) pn_list[8];
static uint8_t __at(0xB808) pn_n;
static uint8_t __at(0xB809) pn_i;
static uint8_t __at(0xB80A) ib_t;        // окно сообщения: кадр открытия
static uint8_t __at(0xB80B) hit_pend;    // выбран удар — выполнить в такте боя (меню закрыто)
static uint8_t __at(0xB80D) bz_u;        // берсерк стреляет после своего окна (#FF — никто)
static uint8_t __at(0xB80E) bz_k;        //   выстрелов сделано (до 10)
static uint8_t __at(0xB80F) fl_u;        // паникующий бежит по пути (#FF — никто): дошёл — время 0
static uint16_t __at(0xB810) bt_dep;     // развёртывание карты (его nextStage — bstage.c)
static uint8_t __at(0xB813) bt_cutq;     // брифинг с геоскейпа ещё не открывался — его заставка (st_brief_cut)
// Выстрел ждёт поворота (UnitTurnBState перед ProjectileFlyBState, BattlescapeGame.cpp:1517): клетка цели
static uint8_t __at(0xB814) sh_pend;
static uint8_t __at(0xB815) sh_x;
static uint8_t __at(0xB816) sh_y;
static uint8_t __at(0xB812) bt_stage;    // load_gen собирает следующую фазу (отряд — прежний)

static const wdef_t w_battle[] = {
	// Виджет карты: рисует экран (EVT_DRAW) и отдаёт клики экрану (EVT_BUTTON, arg 0) —
	// по ним боец идёт в клетку. Панель ниже перекрыта своими кнопками.
	CUSR(0, 0, 320, VIEW_H, DYN(0), A_CUSTOM, 0),
	// Панель ICONS: кнопки на тех же местах, что в оригинале (BattlescapeState.cpp:100-115).
	HOT(48, 144, 32, 16, A_CUSTOM, 1, 0),            // боец на этаж выше (btnUnitUpClick: гравилифт, полёт)
	HOT(48, 160, 32, 16, A_CUSTOM, 2, 0),            // на этаж ниже
	HOT(80, 144, 32, 16, A_CUSTOM, 3, 'q'),          // этаж вверх (и Q)
	HOT(80, 160, 32, 16, A_CUSTOM, 4, 'a'),          // этаж вниз (и A)
	HOT(112, 144, 32, 16, A_CUSTOM, 23, 'm'),        // мини-карта (btnShowMapClick, keyBattleMap)
	HOT(112, 160, 32, 16, A_CUSTOM, 10, 'k'),        // присесть и встать
	HOT(144, 144, 32, 16, A_CUSTOM, 5, 'i'),         // инвентарь
	HOT(144, 160, 32, 16, A_CUSTOM, 6, 'c'),         // центрировать на бойце
	HOT(176, 144, 32, 16, A_CUSTOM, 7, 0),           // следующий боец
	HOT(176, 160, 32, 16, A_CUSTOM, 20, 0),          // следующий, этого больше не выбирать (btnNextStopClick)
	CUSR(49, 177, 10, 23, NOSTR, A_CUSTOM, 21),      // потратить всё время — правой кнопкой (btnZeroTUsClick)
	HOT(208, 144, 32, 16, A_CUSTOM, 9, 0),           // показывать все этажи или только текущий
	HOT(208, 160, 32, 16, A_CUSTOM, 22, 0),          // меню паузы (btnHelpClick)
	HOT(240, 144, 32, 16, A_CUSTOM, 8, 0),           // конец хода
	HOT(240, 160, 32, 16, A_CUSTOM, 18, ESC),        // прервать миссию (btnAbortClick)
	// резерв времени (BattlescapeState::btnReserveClick): не резервировать, навскидку, очередь, прицельный
	HOT(60, 177, 17, 11, A_CUSTOM, 11, 0),
	HOT(78, 177, 17, 11, A_CUSTOM, 12, 0),
	HOT(78, 189, 17, 11, A_CUSTOM, 13, 0),
	HOT(60, 189, 17, 11, A_CUSTOM, 14, 0),
	HOT(96, 177, 10, 23, A_CUSTOM, 15, 0),           // резерв на колено (btnReserveKneelClick)
	HOT(8, 148, 32, 48, A_CUSTOM, 16, 0),            // предмет в левой руке (btnLeftHandItemClick)
	HOT(280, 148, 32, 48, A_CUSTOM, 17, 0),          // в правой
	HOT(107, 177, 164, 23, A_CUSTOM, 19, 0),         // показатели — окно характеристик (btnStatsClick)
};

// UnitInfoState: экран рисует bstats.c, «<<» и «>>» — соседний боец, клик ниже — закрыть
static const wdef_t w_uinfo[] = {
	CUS(0, 20, 320, 180, DYN(0), A_CUSTOM, 1),
	BTN(2, 2, 14, 18, UI_EL_BUTTON, DYN(1), A_CUSTOM, 2, 0),
	BTN(304, 2, 14, 18, UI_EL_BUTTON, DYN(2), A_CUSTOM, 3, 0),
};

// ActionMenuState: окно поверх боя без своего фона — пункты рисует bmenu.c, клики и наведение
// разбирает экран (правая кнопка — закрыть)
static const wdef_t w_amenu[] = {
	CUSR(0, 0, 320, 200, DYN(0), A_CUSTOM, 1),
};

// NextTurnState (REF/OpenXcom/src/Battlescape/NextTurnState.cpp): окно 320x200 на фоне TAC00.SCR,
// крупно по центру — ход, сторона и «нажмите кнопку»; любая кнопка или клавиша закрывает.
// Заголовок STR_OPENXCOM — добавка OpenXcom, в оригинале его нет.
static const wdef_t w_next[] = {
	WIN(0, 0, 320, 200, UI_EL_MESSAGEWINDOWS),
	TXT(0, 92, 320, 17, UI_EL_MESSAGEWINDOWS, DYN(0), TC | BIG),
	TXT(0, 108, 320, 17, UI_EL_MESSAGEWINDOWS, DYN(1), TC | BIG),
	TXT(0, 132, 320, 17, UI_EL_MESSAGEWINDOWS, STR_PRESS_BUTTON_TO_CONTINUE, TC | BIG),
	HOT(0, 0, 320, 200, A_CUSTOM, 1, 0),
};

// PauseState(OPT_BATTLESCAPE) — в bsave.c (bs_pause_get): Load / Save / Abandon / Options, Ironman

// InfoboxState (Battlescape/InfoboxState.cpp:36-65): рамка 261x122 в (34, 10) толщиной 9 с контрастом,
// крупный текст по центру с переносом
static const wdef_t w_info[] = {
	CUS(34, 10, 261, 122, NOSTR, A_POP, 0),
	TXT(39, 15, 251, 112, UI_EL_INFOBOX, DYN(0), TC | TM | TW | BIG),
};

static const scr_t tab[] = {
	SCR(SCR_INFOBOX, UI_SCR_BATTLESCAPE, RES_PAL_BATTLESCAPE, 0, SF_POPUP | SF_RAWPAL | SF_CONTRAST, w_info),
	SCR(SCR_BATTLE, UI_SCR_SAVEMENUS, RES_PAL_BATTLESCAPE, 0, SF_RAWPAL, w_battle),
	SCR(SCR_NEXT_TURN, UI_SCR_BATTLESCAPE, RES_PAL_BATTLESCAPE, RES_TAC00_SCR, SF_RAWPAL | SF_CONTRAST, w_next),
	SCR(SCR_ACTION_MENU, UI_SCR_BATTLESCAPE, RES_PAL_BATTLESCAPE, 0, SF_POPUP | SF_RAWPAL, w_amenu),
	SCR(SCR_PRIME, UI_SCR_BATTLESCAPE, RES_PAL_BATTLESCAPE, 0, SF_POPUP | SF_RAWPAL, w_amenu),   // окно рисует bgren.c
	SCR(SCR_UNIT_INFO, UI_SCR_STATS, RES_PAL_BATTLESCAPE, 0, SF_RAWPAL, w_uinfo),
};

// Запись юнита для вида — в рабочую страницу; bv_sync переносит их виду
static void ru_put(uint8_t i)
{
	const unit_t *u = &units[i];
	runit_t r;
	r.x = u->x; r.y = u->y; r.z = u->z; r.dir = u->dir;
	// без своего листа рисуется только боец X-COM (лист по частям)
	r.flags = (u->alive && u->seen && (u->sheet || u->type == 0xFFFF) ? RU_ALIVE : 0)
		| (u->kneel ? RU_KNEEL : 0) | (u->size > 1 ? RU_BIG : 0);
	r.sheet = u->sheet;
	r.pad[0] = r.pad[1] = 0;
	far_write(FAR(pf_page + 1, TL_RUNITS) + (uint16_t)i * sizeof r, &r, sizeof r);
}

// Юнит изменился: запись виду и перерисовка его клетки
static void unit_changed(uint8_t i)
{
	ru_put(i);
	bv_sync(nunits);
	bv_cell(units[i].x, units[i].y, units[i].z);
}

// Видимость (vision.c): кого из пришельцев отряд заметил впервые — показать (запись виду и
// перерисовка их клеток; крупный — все четыре)
static uint8_t nmarks, marks_u[10];     // значки замеченных: сколько и чьи
static void marks_on(void)
{
	marks_show(nmarks, ui_color_in(UI_SCR_BATTLESCAPE, UI_EL_VISIBLEUNITS, 0));
}

static uint8_t __at(0xB80C) wl_spot;     // на этом шаге замечен новый пришелец — путь обрывается

static void see_update(void)
{
	uint8_t list[16];
	vu_t v[MAX_BUNITS];                  // копия на стеке: банку 32 память банка 31 не видна
	vis_fill(v, nunits, 1);              // (bloot.c, банк 40)
	lt_units(v, nunits);                 // свет бойцов сдвинулся — тень клеток и перерисовка (blight.c)
	int16_t r[4];                        // туман войны: перерисовать открытое в нарисованной области
	r[0] = vx_lo; r[1] = vx_hi; r[2] = vy_lo; r[3] = vy_hi;
	vis_view(dl_ok ? r : 0);
	uint8_t n = vis_seen(v, nunits, list, sizeof list);
	if (vis_fog_rect(r)) bw_repaint(r[0], r[1], r[2], r[3]);   // на середине шага — вместе с его кадром
	if (bt_side == FACTION_PLAYER) {     // выбранный сдвинулся — видят ли его пришельцы
		aictx_t c;
		ai_ctx(&c);
		ai_spot(&c, sel);
	}
	// значки над панелью — кого видит выбранный боец (updateSoldierInfo: getVisibleUnits)
	for (uint8_t i = 0; i < nunits; i++) if (units[i].seen) v[i].flags |= VU_SEEN;
	nmarks = vis_list(v, nunits, sel, marks_u, sizeof marks_u);
	if (bt_side == FACTION_PLAYER && ai_spotted(sel, marks_u, nmarks)) wl_spot = 1;   // новые для него
	marks_on();
	if (!n) return;
	for (uint8_t i = 0; i < n; i++) units[list[i]].seen = 1;
	for (uint8_t i = 0; i < n; i++) ru_put(list[i]);
	bv_sync(nunits);
	for (uint8_t i = 0; i < n; i++) {
		const unit_t *a = &units[list[i]];
		for (uint8_t q = 0; q < a->size * a->size; q++)
			bv_cell((uint8_t)(a->x + (q & 1)), (uint8_t)(a->y + (q >> 1)), a->z);
	}
}

// Конец хода (SavedBattleGame::endTurn:903-917): все не свои — невидимы, и сразу обзор отряда заново
// (recalculateFOV) — кого видно с мест бойцов, тот снова виден; остальные стираются с карты
static void hide_aliens(void)
{
	uint8_t was[MAX_BUNITS];
	for (uint8_t i = nsold; i < nunits; i++) {   // захваченный пришелец — свой, виден всегда
		was[i] = units[i].seen;
		if (units[i].faction != FACTION_PLAYER) units[i].seen = 0;
		ru_put(i);
	}
	bv_sync(nunits);
	see_update();
	for (uint8_t i = nsold; i < nunits; i++) {
		const unit_t *a = &units[i];
		if (!was[i] || a->seen) continue;
		for (uint8_t q = 0; q < a->size * a->size; q++)
			bv_cell((uint8_t)(a->x + (q & 1)), (uint8_t)(a->y + (q >> 1)), a->z);
	}
}

// Значок на экране: клетка под курсором — значок i (y = 128 - 13 i, x 300..314, 12 строк)
static uint8_t mark_at(void)
{
	if (cursor_x < 300 || cursor_x >= 315 || cursor_y > 139) return 0xFF;
	uint8_t i = (uint8_t)((139 - cursor_y) / 13);
	if (i >= nmarks || cursor_y < 128 - 13 * (int16_t)i) return 0xFF;
	return i;
}

// Номер бойца в клетке + 1 (0 — никого): по нему выбирают щелчком
static uint8_t unit_no(uint8_t z, uint8_t y, uint8_t x)
{
	for (uint8_t i = 0; i < nunits; i++) {
		const unit_t *u = &units[i];
		uint8_t uz = u->z, uy = u->y, ux = u->x;
		if (u->alive && uz == z && uy == y && ux == x) return (uint8_t)(i + 1);
	}
	return 0;
}

// Навести камеру на выбранного бойца (кнопка «центрировать», как в оригинале)
static void center_on_unit(void)
{
	if (!nunits) return;
	const unit_t *u = &units[sel];
	bv_center(u->x, u->y);
}

// ---------------------------------------------------------------- ход бойца
// Поиск пути — волна по клеткам (pathfind.c, банк 30); рабочие массивы — в своей странице пула.
#define STEP_TU        4                 // единиц времени за шаг (в оригинале зависит от пола)
#define PATH_MAX       24

static uint8_t path[PATH_MAX], path_n, path_i;   // направления шагов
static uint8_t move_wait;                        // кадров до следующего шага
static uint8_t turn_dir = 0xFF;                  // куда разворачивается боец (правая кнопка)
static uint8_t ndoors;                           // дверей среди частей карты (отладка)
static uint8_t wl_x, wl_y;                       // куда идёт шагающий боец

// Смещения восьми направлений (0 — север, дальше по часовой, как в оригинале)
// Своя копия: таблицы из банка поиска пути видны только при подключённом том банке
static const int8_t dir_dx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
static const int8_t dir_dy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };

// Следующий и предыдущий боец отряда: выбор, камера на него и отмена начатого пути
// (BattlescapeState::btnNextSoldierClick — в оригинале камера тоже переезжает)
// SavedBattleGame::selectNextPlayerUnit (checkReselect): живой, не отмеченный «больше не выбирать»
// Свой — и захваченный пришелец (getFaction() == FACTION_PLAYER)
static void sel_step(uint8_t back)
{
	uint8_t s = sel;
	for (uint8_t k = 0; k < nunits; k++) {
		s = (uint8_t)(back ? (s ? s : nunits) - 1 : s + 1 < nunits ? s + 1 : 0);
		const unit_t *u = &units[s];
		if (u->alive && !u->done && u->faction == FACTION_PLAYER) break;
	}
	sel = s;
}

static void sel_next(void)
{
	if (!nsold) return;
	sel_step(0);
	path_n = 0;
	see_update();
	center_on_unit();
	ui_dirty(0);
}

static void sel_prev(void)
{
	if (!nsold) return;
	sel_step(1);
	path_n = 0;
	see_update();
	center_on_unit();
	ui_dirty(0);
}

// Карта для банка клеток (doors.c): двери и цена прохода считаются там
static dmap_t bmap;

// Створки НЛО едут (doors_anim): следующий кадр в таблицу вида и перерисовка их клеток.
// 1 — створки есть (их клетки уже перерисованы)
static uint8_t an_on, an_tm;             // едут; кадр (frames), когда сменили их кадр
static uint8_t bl_tm;                    // кадр прошлого шага мигания значков
static uint8_t door_anim_step(void)
{
	uint8_t parts[5], cl[15];
	an_on = doors_anim(&bmap, parts, cl);
	an_tm = (uint8_t)frames;
	for (uint8_t i = 0; parts[i]; i++) bv_tile(parts[i]);
	bv_cells(cl);
	for (uint8_t i = 0; cl[i * 3] != 0xFF; i++) {
		vis_cell(cells, cl[i * 3], cl[i * 3 + 1], cl[i * 3 + 2], pf_page);   // створка уже не держит обзор
	}
	// обзор отряда — раз, когда створки доехали: после смены клетки он пересчитывает сектора всех
	// бойцов (~20 кадров), а на каждом из 7 кадров створки это растягивало открывание на секунды
	if (cl[0] != 0xFF && !an_on) see_update();
	return cl[0] != 0xFF;
}

// Открыть дверь в направлении dir и перерисовать изменившиеся клетки.
// 0 — открыли, 1 — не хватило времени, 2 — двери нет, 3 — створка НЛО ещё едет.
static uint8_t door_try(unit_t *u, uint8_t dir, uint8_t rclick)
{
	uint8_t list[8], spent = 0;
	memset(list, 0xFF, sizeof list);     // #FF — конец списка: координаты меньше 64
	uint8_t r = door_open(&bmap, u->x, u->y, u->z, dir, rclick, u->tu, &spent, list, 4);
	if (r) return r;
	u->tu -= spent;
	if (door_anim_step()) return 0;      // створка НЛО поехала: кадр 1 (Tile::openDoor)
	for (uint8_t i = 0; i < 4 && list[i * 2] != 0xFF; i++) {
		bv_cell(list[i * 2], list[i * 2 + 1], u->z);
		vis_cell(cells, list[i * 2], list[i * 2 + 1], u->z, pf_page);
	}
	see_update();
	return 0;
}

// Присесть или встать (BattlescapeGame::kneel): 4 единицы времени вниз, 8 вверх.
// Сидящего бойца хуже видно и точнее стреляет — это появится вместе с видимостью и стрельбой.
// Боец на этаж выше или ниже (BattlescapeState::btnUnitUpClick -> Pathfinding::validateUpDown,
// BattlescapeGame::moveUpDown): гравилифт в клетке и над (под) ней, или летающий в пустоту
// (вверх — если над ним нет пола, вниз — если под ним); цена — 8 (getTUCost для вертикали),
// сидящий сперва встаёт
#define PF_GRAVLIFT 16
static uint8_t floor_flags(uint8_t x, uint8_t y, uint8_t z, uint8_t *part)
{
	uint8_t c;
	far_read(cells + ((uint32_t)((uint16_t)z * m_sy + y) * m_sx + x) * 4, &c, 1);
	*part = c;
	return c ? far_byte(FAR(pf_page, PF_FLAGS) + c) : 0;
}

static void unit_updown(uint8_t up)
{
	if (!nsold || bv_walking() != 0xFF || bt_side != FACTION_PLAYER) return;
	uint8_t i = sel;
	unit_t *u = &units[i];
	if (up ? u->z + 1 >= m_sz : !u->z) return;
	uint8_t nz = up ? u->z + 1 : u->z - 1, ps, pd;
	uint8_t fs = floor_flags(u->x, u->y, u->z, &ps), fd = floor_flags(u->x, u->y, nz, &pd);
	uint8_t ok = ps && pd && (fs & PF_GRAVLIFT) && (fd & PF_GRAVLIFT);
	if (!ok && u->fly) ok = up ? (!pd || (fd & 1)) : (!ps || (fs & 1));
	if (!ok) return;
	if (u->kneel) do_kneel();
	if (u->kneel) return;
	if (!reserve_ok(i, 8)) return;
	if (u->tu < 8) { hud_warn(STR_NOT_ENOUGH_TIME_UNITS); return; }
	u->tu -= 8;
	u->z = nz;
	ru_put(i);
	bv_sync(nunits);
	bv_set_level(nz, 0);
	see_update();
	ui_dirty(0);
}

// Резерв времени для хода ценой cost (BattlescapeGame::checkReservedTU, bhud.c)
static const uint8_t res_ba[4] = { BA_NONE, BA_SNAPSHOT, BA_AUTOSHOT, BA_AIMEDSHOT };
static uint8_t reserve_ok(uint8_t i, uint8_t cost)
{
	const unit_t *u = &units[i];
	rsreq_t r;
	r.unit = i; r.page = pf_page; r.tu_max = u->tu_max; r.tu = u->tu; r.kneeled = u->kneel;
	r.reserve = res_ba[bt_reserve & 3]; r.res_kneel = bt_res_kneel; r.hand = u->hand;
	return hud_reserve(&r, cost);
}

static void do_kneel(void)
{
	if (!nunits || bv_walking() != 0xFF) return;
	uint8_t i = sel;
	unit_t *u = &units[i];
	if (u->type != 0xFFFF) return;       // только солдат (getType() == "SOLDIER")
	uint8_t cost = u->kneel ? KNEEL_TU_UP : KNEEL_TU_DOWN;
	// BattlescapeGame::kneel: присесть при резерве «на колено» можно всегда, иначе — резерв
	if (!(!u->kneel && bt_res_kneel) && !reserve_ok(i, cost)) return;
	if (u->tu < cost) { hud_warn(STR_NOT_ENOUGH_TIME_UNITS); return; }
	u->tu -= cost;
	u->kneel = !u->kneel;
	path_n = 0;
	unit_changed(i);
	see_update();                        // рост сменился — глаза могли опуститься или подняться (kneel:338)
	ui_dirty(0);
}

// Повернуться на одну восьмую в сторону d (в оригинале поворот при ходьбе бесплатен и
// идёт по одному шагу за такт — отсюда и разворот на месте перед шагом)
static void turn_to(uint8_t i, uint8_t d)
{
	unit_t *u = &units[i];
	uint8_t diff = (uint8_t)((d - u->dir) & 7);
	u->dir = (uint8_t)((u->dir + (diff && diff <= 4 ? 1 : 7)) & 7);
	unit_changed(i);
	// повернулся — другой сектор обзора (UnitTurnBState); перед выстрелом — только на последнем шаге: сектор в новом
	// направлении стоит до ~90 кадров, разворот на 180° шёл бы секунды (промежуточные сектора не открываются — 14_todo)
	if (!sh_pend || u->dir == d) see_update();
}

// Один шаг по пути: поворот, открывание двери, перенос в клетку и расход времени
static void step_unit(void)
{
	if (!nunits || path_i >= path_n) { path_n = 0; return; }
	uint8_t i = sel;
	unit_t *u = &units[i];
	uint8_t d = path[path_i];
	if (u->kneel) {                                  // идти на коленях нельзя — сперва встать
		if (u->tu < KNEEL_TU_UP) { path_n = 0; return; }
		u->tu -= KNEEL_TU_UP;
		u->kneel = 0;
		unit_changed(i);
		return;
	}
	if (u->dir != d) {                               // сперва развернуться лицом к шагу; поворот
		wl_spot = 0;                                 //   открыл нового пришельца — стоп
		turn_to(i, d);                               //   (UnitWalkBState.cpp:446-468)
		if (wl_spot) path_n = 0;
		return;
	}
	uint8_t r = door_try(u, d, 0);                   // дверь открывается вместо шага, створку
	if (r == 1) { path_n = 0; hud_warn(STR_NOT_ENOUGH_TIME_UNITS); }   //   НЛО ждут; не хватило
	if (r != 2) return;                              //   времени — путь прерван
	int16_t nx = (int16_t)u->x + dir_dx[d], ny = (int16_t)u->y + dir_dy[d];
	if (nx < 0 || ny < 0 || nx >= m_sx || ny >= m_sy) { path_n = 0; return; }
	uint8_t cost = cell_cost(&bmap, (uint8_t)nx, (uint8_t)ny, u->z, d, STEP_TU);
	if (!reserve_ok(i, cost)) { path_n = 0; return; }   // UnitWalkBState: checkReservedTU
	if (u->tu < cost) { path_n = 0; hud_warn(STR_NOT_ENOUGH_TIME_UNITS); return; }
	uint8_t ox = u->x, oy = u->y, oz = u->z;
	uint8_t nz = cell_step_z(&bmap, ox, oy, oz, (uint8_t)nx, (uint8_t)ny);   // лестница вверх, падение вниз
	u->tu -= cost;
	if (u->en > 1) u->en--;              // энергия тратится медленнее времени
	path_i++;
	if (path_i >= path_n) path_n = 0;
	if (nz != oz) {                      // сменился этаж — пока скачком, камера едет за бойцом
		u->x = (uint8_t)nx; u->y = (uint8_t)ny; u->z = nz;   // (Camera::setViewLevel)
		ru_put(i);
		bv_sync(nunits);
		bv_set_level(nz, 0);
		see_update();
		ui_dirty(0);
		return;
	}
	// Шаг — фазами ходьбы (bv_walk): боец числится в прежней клетке до середины пути
	move_wait = 0;                       // между клетками пути паузы нет
	wl_x = (uint8_t)nx; wl_y = (uint8_t)ny;
	bv_walk(i, ox, oy, (uint8_t)nx, (uint8_t)ny, oz, d);
}

// ---------------------------------------------------------------- сгенерированная карта
// Генератор (mapgen.c, банк 29) собирает поле из блоков террейна, загрузка миссии (bload.c, банк
// 30) — наборы частей, листы бойца и курсора, отряд и стрелку; всё складывается в рабочую
// страницу, вид (bview.c) забирает к себе свои таблицы.
static uint8_t load_gen(uint16_t terrain)
{
	bload_t q;
	bvload_t v;
	bt_live = 0;
	q.terrain = terrain; q.deploy = mis_deploy; q.ufo = mis_ufo; q.craft = mis_craft; q.crew = mis_crew;
	q.page = pf_page;
	aliens_free();                       // листы пришельцев прошлой карты
	if (!bat_load(&q)) return 0;
	// следующая фаза — прежний отряд (его заново ставит расстановка), иначе — высаженный экипаж
	if (bt_stage) far_write(FAR(pf_page + 1, TL_UNITS), units, (uint16_t)nsold * sizeof(unit_t));
	else nsold = q.nunits;
	// Пришельцы: состав — развёртывание миссии (у сбитого или севшего НЛО — развёртывание его
	// типа, BattlescapeGenerator::run), места — узлы маршрутов карты
	{
		adreq_t ar;
		ar.deploy = bt_dep = mis_utype != 0xFF ? st_ufo_deploy(mis_utype) : mis_deploy;
		ar.race = mis_race != 0xFF ? mis_race : 0xFFFF;
		ar.ufo = mis_ufo != 0xFFFF || mis_deploy == 0xFFFF;
		ar.page = pf_page;
		ar.terrain = q.terrain;
		ar.stage = bt_stage;
		uint8_t na = aliens_deploy(&ar, nsold, q.sx, q.sy);
		far_read(FAR(pf_page + 1, TL_UNITS), units, (uint16_t)nsold * sizeof(unit_t));
		far_read(FAR(pf_page + 2, TV_AUNITS), units + nsold, (uint16_t)na * sizeof(unit_t));
		nunits = nsold + na;
	}
	vis_build(q.cells, q.sx, q.sy, q.sz, pf_page);   // маска обзора (vision.c)
	lt_build(pf_page, bt_dep, bt_stage);            // тень миссии и свет местности (blight.c)
	vis_blocks();                                    // revealedFloors блоков — открыты сразу
	// Снаряжение отряда (bitems.c): раскладка из кампании — до записей вида (им нужно
	// оружие в руках), но после листов пришельцев и маски обзора: HANDOB берёт слот кэша SD
	if (bt_stage) bi_stage(pf_page, nsold);  // следующая фаза: вещи бойцов — с ними
	else {
		uint8_t sol[MAX_UNITS];
		for (uint8_t i = 0; i < nsold; i++) sol[i] = units[i].sol;
		bi_crew(pf_page, sol, nsold);
	}
	ndoors = q.ndoors;
	m_sx = q.sx; m_sy = q.sy; m_sz = q.sz;
	m_cx = q.cx; m_cy = q.cy; m_cw = q.cw; m_cl = q.cl; m_cbase = q.cbase;
	// корабль с рамкой в клетку открыт сразу (BattlescapeGenerator.cpp:2308)
	if (m_cw) vis_reveal(m_cx ? m_cx - 1 : 0, m_cy ? m_cy - 1 : 0, m_cx + m_cw, m_cy + m_cl);
	cells = q.cells;
	bmap.cells = cells; bmap.sx = m_sx; bmap.sy = m_sy; bmap.sz = m_sz; bmap.page = pf_page;
	v.cells = cells; v.sx = m_sx; v.sy = m_sy; v.sz = m_sz; v.page = pf_page; v.fog = vis_fog_page();
	bv_load(&v);
	for (uint8_t i = 0; i < nunits; i++) ru_put(i);
	bv_sync(nunits);
	ex_obj_setup(pf_page, bt_dep, !bt_stage);   // цели миссии (setupObjectives) — до взрывов крушения
	{                                        // топливо в источники питания, у сбитого НЛО — их взрывы (bexpl.c)
		exreq_t e;
		e.page = pf_page; e.cells = cells; e.sx = m_sx; e.sy = m_sy; e.sz = m_sz; e.n = nunits;
		ex_crash(&e);
	}
	an_on = 0;
	bt_turn = 1;
	pn_n = pn_i = 0;                     // память банка не обнуляется
	hit_pend = wl_spot = sh_pend = 0;
	bz_u = fl_u = 0xFF;
	bt_side = FACTION_PLAYER;
	gen_mode = 1;
	sel = 0;
	if (bt_stage) side_prepare(FACTION_PLAYER);   // prepareNewTurn(false): время и энергия
	else {
		ba_exp_reset();                  // опыт бойцов за бой (bact2.c), очки разбора — с нуля
		stats_crew(nsold);               // боевые показатели, рост и броня отряда (bstats.c)
	}
	bv_sync(nunits);                     // рост и активная рука — в спрайтах (bsprite.c: предмет в руке)
	{                                    // пришельцы ещё никого не видели; бойцы — кого видят сейчас
		aictx_t c;
		ai_ctx(&c);
		ai_tss_init(&c);
	}
	see_update();                        // кого отряд видит с места высадки (рост уже известен — глаза)
	bt_reserve = RES_NONE;
	bt_res_kneel = 0;
	if (nunits) center_on_unit();        // камера на первого бойца отряда
	bt_live = 1;
	return 1;
}

// Панель (bhud.c, банк 33): показатели выбранного бойца, предметы в руках, нажатые кнопки; запись
// панели из юнита — bpanel.c (банк 42: этот банк полон)
#define draw_panel() bp_panel(nsold, sel, bt_reserve, bt_res_kneel, pf_page)

// ---------------------------------------------------------------- ход сторон
// BattlescapeGame::endTurn / SavedBattleGame::endTurn: X-COM -> пришельцы -> (мирные) -> X-COM,
// номер хода растёт, когда ход снова у X-COM. Сторона, к которой перешёл ход, восстанавливает
// время и энергию (BattleUnit::prepareNewTurn -> recoverTimeUnits, bstage.c: вес снаряжения и
// раны), чужие прячутся до нового пересчёта обзора. После хода — окно NextTurnState.
// Хода пришельцев (ИИ) ещё нет: их ход кончается сразу.
// Паника стороны (bact2.c, банк 37): список — через стек, память этого банка оттуда не видна
static void panic_roll(uint8_t side)
{
	uint8_t l[8];
	if (ba_stun(pf_page, side, nunits)) {    // очнулись — на карту (вид заново: тело убрано)
		for (uint8_t i = 0; i < nunits; i++) ru_put(i);
		bv_sync(nunits);
		bv_redraw();
	}
	pn_n = ba_panic(pf_page, side, nunits, l, sizeof l);
	memcpy(pn_list, l, sizeof l);
	pn_i = 0;
}

static void side_prepare(uint8_t side)
{
	st_side_prepare(side, nunits, pf_page);   // bstage.c (банк 32): этот банк полон
}

static uint8_t battle_end(uint8_t aborted);   // конец боя (ниже)

// BattlescapeGame::endTurn: горячие гранаты на земле взрываются, таймеры прочих — минус ход
// (bexpl.c, банк 39). 1 — бой кончился
static uint8_t fuses(void)
{
	exreq_t q;
	q.page = pf_page; q.cells = cells; q.sx = m_sx; q.sy = m_sy; q.sz = m_sz; q.n = nunits;
	if (!ex_turn(&q)) return 0;
	see_update();
	return battle_end(0);
}

static void end_turn(void)
{
	if (fuses() || battle_end(0)) return;   // пришельцев или отряда нет — разбор
	bt_side = FACTION_HOSTILE;
	side_prepare(FACTION_HOSTILE);
	side_prepare(FACTION_NEUTRAL);       // ход мирных — следом за пришельцами (bai.c)
	panic_roll(FACTION_HOSTILE);         // prepareNewTurn
	for (uint8_t i = 0; i < nsold; i++) ru_put(i);
	hide_aliens();                       // setVisible(false) не своим, обзор заново
	path_n = 0;
	turn_dir = 0xFF;
	bv_pause();                          // окно хода рисует в основной холст, карту не трогает
	marks_show(0, 0);
	UI_GO(A_PUSH, SCR_NEXT_TURN);
}

static void next_turn_close(void)
{
	if (bt_side == FACTION_HOSTILE) {    // ход пришельцев — ИИ по тактам (bai.c)
		aictx_t c;
		ai_ctx(&c);
		ai_start(&c);
	} else bs_auto(bt_turn);             // Ironman: автосохранение (NextTurnState.cpp:186-190)
	UI_GO(A_POP, 0);                     // назад в бой: вид соберётся заново (bv_draw)
}

// Такт хода пришельцев (bai.c): сдвинулись или стреляли — обзор отряда заново; походили все —
// ход X-COM и его окно
// BattlescapeMessage «Hidden Movement» (Map.cpp:96-101, 221-228): окно на месте карты на фоне
// TAC00.SCR, крупно по центру, пока ходит невидимый пришелец (bai.c AI_HIDDEN). Не окно
// интерфейса: рисуется в основной холст, а вид просто перестаёт показывать карту — её холсты
// целы, и вернуть её — без пересборки (окна интерфейса в бою закрываются полной перерисовкой)
uint8_t hid_on;                          // в Win1: читают падение бойца (bdie.c, Map::setUnitDying) и взрыв (bexpl.c)
static void hidden_show(uint8_t on)
{
	hid_on = on;
	bv_message(on);
	if (!on) { marks_on(); return; }
	marks_show(0, 0);
	st_hidden_draw();                    // окно и надпись (bstage.c: этот банк полон)
}

// Конец боя (BattlescapeGame::checkForCasualties -> finishBattle): живых пришельцев или бойцов
// не осталось, снесены цели MUST_DESTROY (BattlescapeGame.cpp:483: finishBattle(false)), или миссию
// прервали — разбор (bdeb.c). 1 — бой кончился
static uint8_t battle_end(uint8_t aborted)
{
	uint8_t xc, al = st_alive(nunits, &xc);
	if (!aborted && al && xc && ex_obj() != (OB_ALL | OB_MUST)) return 0;
	debreq_t q;
	q.page = pf_page; q.n = nunits; q.nsold = nsold; q.aborted = aborted; q.ufo = mis_ufo != 0xFFFF;
	q.craft = mis_crew; q.dep = bt_dep;
	// Многофазная миссия (finishBattle: nextStage и inExitArea — живые при победе, на END_POINT при
	// прерывании): итог фазы копится, карта — следующей фазы, отряд — с собой (bstage.c)
	uint16_t nx = st_next(bt_dep);
	if (nx != 0xFFFF && (aborted ? st_exit(pf_page, nsold, 0) : xc)) {
		if (aborted) st_exit(pf_page, nsold, 1);   // оставшиеся вне зоны выхода — выбыли
		deb_stage(&q, !al);
		mis_deploy = nx; mis_utype = 0xFF; mis_ufo = 0xFFFF;
		bt_stage = 1;
		load_gen(0xFFFF);
		bt_stage = 0;
		st_brief_stage(1);               // брифинг фазы поверх боя (BriefingState), OK — в бой
		bv_pause();                      // окно рисует в основной холст, карту не трогает
		marks_show(0, 0);
		UI_GO(aborted ? A_POP_PUSH : A_PUSH, SCR_BRIEFING);
		return 1;
	}
	deb_start(&q);
	if (hid_on) hidden_show(0);
	bv_pause();
	marks_show(0, 0);
	if (!deb_cut()) UI_GO(aborted ? A_POP_PUSH : A_PUSH, SCR_DEBRIEFING);   // прервали — из окна вопроса
	return 1;
}

static void ai_ctx(aictx_t *c)
{
	c->page = pf_page; c->cells = cells; c->sx = m_sx; c->sy = m_sy; c->sz = m_sz; c->n = nunits; c->nsold = nsold;
	c->turn = (uint8_t)bt_turn;
}

// Огонь в ответ на действие юнита m (bai.c ai_react): 1 — кто-то стрелял (конец боя — у вызывающего)
static uint8_t react(uint8_t m)
{
	aictx_t c;
	ai_ctx(&c);
	if (!ai_react(&c, m)) return 0;
	see_update();
	return 1;
}

static void ai_run(void)
{
	aictx_t c;
	ai_ctx(&c);
	uint8_t r = ai_tick(&c);
	if (r & AI_SEE) see_update();
	if (r & AI_HIT) { if (battle_end(0)) return; ui_dirty(0); }   // панель — только после выстрела
	if (!(r & AI_DONE)) {                // «Hidden Movement»: ходит невидимый — окно вместо карты
		uint8_t want = (r & AI_HIDDEN) != 0, on = hid_on;
		if (want != on) hidden_show(want);
		return;
	}
	if (hid_on) hidden_show(0);          // взрывы — на карте
	if (fuses()) return;
	bt_side = FACTION_PLAYER;
	bt_turn++;
	side_prepare(FACTION_PLAYER);
	panic_roll(FACTION_PLAYER);          // prepareNewTurn
	ai_round(&c, bt_turn);               // что пришельцы знают об отряде (turnsSinceSpotted)
	// выбранного убили или он вернулся к пришельцам (контроль разума кончился) — следующий свой
	if (!units[sel].alive || units[sel].faction != FACTION_PLAYER) sel_step(0);
	hide_aliens();                       // ушедшие из вида за свой ход — невидимы (endTurn)
	if (hid_on) hidden_show(0);
	bv_pause();
	marks_show(0, 0);
	UI_GO(A_PUSH, SCR_NEXT_TURN);
}


// ---------------------------------------------------------------- характеристики
static void uinfo_draw(void)
{
	stats_unit(sel);                     // показатели — из юнита (bstats.c)
}

// ---------------------------------------------------------------- выстрел и бросок
// ProjectileFlyBState::init: проверки, поворот к цели, время, пули или бросок — bact.c (банк 36),
// траектория и урон — bfire.c (банк 35), полёт на экране — bfx.c (банк 32). Здесь — плашка
// с отказом, огонь в ответ и конец боя.
static void aim_off(void)
{
	bt_aim = 0;
	bv_aim(0);
	bp_clear();                          // путевые точки ракеты (bproj.c)
}


// Следующий запаниковавший: «… has panicked» / «… has gone berserk» в окне, камера на него, если виден
static void panic_show(void)
{
	uint8_t e = pn_list[pn_i++], i = e & 0x3F;
	unit_t *u = &units[i];
	if (e & 0x80) { bz_u = i; bz_k = 0; }   // после окна — стрельба (UnitPanicBState)
	if (e & 0x40) {                          // бросил оружие и бежит; пришелец — просто стоит
		if (u->faction == FACTION_PLAYER && (path_n = ba_flee(pf_page, i, path, PATH_MAX)) != 0) { sel = i; path_i = 0; fl_u = i; }
		else u->tu = 0;                      // некуда бежать — стоит
	}
	char name[48];
	uint8_t fem = stats_name(u->sol, u->type, 0, name);   // строки — по роду (getString(id, gender))
	str_fmt(ui_msg, str_get((e & 0x80) ? STR_HAS_GONE_BERSERK_MALE + fem : STR_HAS_PANICKED_MALE + fem), name, "");
	if (u->seen || u->faction == FACTION_PLAYER) bv_center(u->x, u->y);
	bv_snapshot();
	marks_show(0, 0);
	UI_GO(A_PUSH, SCR_INFOBOX);
}

static void shoot(uint8_t tx, uint8_t ty)
{
	uint8_t i = sel;
	if (bt_action == BA_PANIC || bt_action == BA_MINDCONTROL) {   // пси-усилитель (bpsi.c)
		uint16_t s = psi_player(i, tx, ty, bv_level(), bt_action, bt_action_tu, nunits);
		aim_off();
		if (s == STR_NOT_ENOUGH_TIME_UNITS) { hud_warn(s); return; }
		if (!s) { ui_dirty(0); return; }     // при успехе — без: перерисовка карты вернула бы сплит над окном
		str_copy(s, ui_msg, sizeof ui_msg);  // InfoboxState: «Morale attack / Mind control successful»
		see_update();                        // захваченный смотрит за отряд (calculateFOV(target))
		bv_snapshot();
		marks_show(0, 0);
		UI_GO(A_PUSH, SCR_INFOBOX);
		return;
	}
	// сперва — поворот к цели по шагу, 1 TU за шаг (UnitTurnBState::think: spendTimeUnits(1), обзор на каждом шаге);
	// у техники с башней поворачивается только башня (look в bact2.c), удар — по клетке, куда смотрит
	uint8_t d = bt_action != BA_HIT ? hwp_turn(i, tx, ty) : 0xFF;   // bhwp.c
	if (d != 0xFF) {
		sh_pend = 1; sh_x = tx; sh_y = ty;
		turn_dir = d; move_wait = 0;
		return;
	}
	bafire_t q;                             // проверки, поворот, время, пули и бросок — bact.c (банк 36)
	q.s.page = pf_page; q.s.cells = cells; q.s.sx = m_sx; q.s.sy = m_sy; q.s.sz = m_sz;
	q.s.shooter = i; q.s.n = nunits; q.s.tx = tx; q.s.ty = ty;
	q.s.tz = bt_action == BA_HIT ? units[i].z : bv_level();
	q.s.action = bt_action; q.s.acc = bt_acc; q.hand = bt_hand | BA_CAM; q.tu = bt_action_tu;
	uint16_t r = ba_fire(&q);
	if (r == 0xFFFF) { aim_off(); return; }
	if (r) { hud_warn(r); return; }
	unit_changed(i);                     // повернулся
	aim_off();
	see_update();
	if (bt_action != BA_HIT) react(i);   // после выстрела — огонь в ответ (удар его не вызывает)
	if (!battle_end(0)) ui_dirty(0);     // последний пришелец выбыл — разбор (бой не перерисовывать)
}

// ---------------------------------------------------------------- меню действий
// BattlescapeState::handleItemClick -> ActionMenuState: пункты — по предмету в руке (bmenu.c),
// выбранное действие ждёт цели (прицел и выстрел — дальше)
static uint8_t am_hl = 0xFF;             // пункт под курсором

static void amenu_open(uint8_t right)
{
	if (!nsold || bv_walking() != 0xFF || bt_side != FACTION_PLAYER) return;
	uint8_t i = sel;
	const unit_t *u = &units[i];
	amreq_t r;
	r.unit = i; r.right = right; r.tu_max = u->tu_max; r.firing = u->firing; r.throwing = u->throwing;
	r.melee = u->melee; r.psi_skill = u->psi_skill; r.hp = u->hp; r.hp_max = u->hp_max;
	r.kneel = u->kneel; r.page = pf_page;
	if (!am_build(&r)) return;
	bt_hand = right;
	units[i].hand = right;               // setActiveHand
	am_hl = 0xFF;
	path_n = 0;
	bv_snapshot();                       // карта остаётся под меню картинкой
	marks_show(0, 0);
	UI_GO(A_PUSH, SCR_ACTION_MENU);
}

// BattlescapeGame::handleNonTargetAction, BA_PRIME: время есть — взвести, «граната активирована»
static void prime(uint8_t fuse)
{
	uint8_t i = sel;
	if (units[i].tu < bt_action_tu) { hud_warn(STR_NOT_ENOUGH_TIME_UNITS); return; }
	units[i].tu -= bt_action_tu;
	gr_prime(pf_page, i, bt_hand, fuse);
	hud_warn(STR_GRENADE_IS_ACTIVATED);
}

// PrimeGrenadeState: кнопка таймера — взвести и закрыть оба окна, правая кнопка — назад в меню
static void prime_event(uint8_t ev, uint8_t arg)
{
	if (ev == EVT_DRAW) gr_draw();
	else if (ev == EVT_BUTTON) {
		if (ui_arrow_max) { UI_GO(A_POP, 0); return; }
		uint8_t h = gr_hit(cursor_x, cursor_y);
		if (h == 0xFF) return;
		UI_GO(A_POP2, 0);
		prime(h);
	} else if (ev == EVT_KEY && arg == KEY_ESC) UI_GO(A_POP, 0);
}

static void amenu_event(uint8_t ev, uint8_t arg)
{
	(void)arg;
	switch (ev) {
	case EVT_DRAW: am_draw(am_hl); break;
	case EVT_TICK: {
		uint8_t h = am_hit(cursor_x, cursor_y), o = am_hl;   // ActionMenuItem::mouseIn / mouseOut
		if (h != o) { am_hl = h; am_hover(o, h); }
		break;
	}
	case EVT_BUTTON: {
		if (ui_arrow_max) { UI_GO(A_POP, 0); break; }   // правая кнопка — закрыть
		uint8_t h = am_hit(cursor_x, cursor_y);
		if (h == 0xFF) break;
		bt_action = am_action(h, &bt_action_tu, &bt_acc);
		if (bt_action == BA_NONE) { UI_GO(A_POP, 0); break; }   // отказ (am_action показал строку)
		if (bt_action == BA_PRIME) {         // таймер — окном поверх меню (бесконтактная — сразу 0)
			if (gr_window(pf_page, sel, bt_hand)) UI_GO(A_PUSH, SCR_PRIME);
			else { UI_GO(A_POP, 0); prime(0); }
			break;
		}
		if (bt_action == BA_USE) {           // аптечка — своё окно (bmedi.c), прочее — пока ничего
			UI_GO(md_open(pf_page, sel, bt_hand, bt_action_tu, nunits) ? A_POP_PUSH : A_POP, SCR_MEDIKIT);
			break;
		}
		if (bt_action == BA_HIT) {           // удар — сразу в клетку перед бойцом (ActionMenuState:306)
			hit_pend = 1;                    //   после закрытия меню (такт боя)
			UI_GO(A_POP, 0);
			break;
		}
		// выстрелы и бросок ждут цель: курсор — прицел (BattlescapeGame::setupCursor: CT_AIM; у
		// броска CT_THROW и пуска CT_WAYPOINT — рамка клетки, как обычный); пуск — путевые точки
		bp_start(pf_page, sel, bt_hand);
		bt_aim = (bt_action >= BA_THROW && bt_action <= BA_AIMEDSHOT) || bt_action >= BA_LAUNCH;
		bv_aim(bt_aim && bt_action != BA_THROW && bt_action != BA_LAUNCH);
		UI_GO(A_POP, 0);
		break;
	}
	case EVT_KEY:
		if (arg == KEY_ESC) UI_GO(A_POP, 0);
		break;
	}
}

// Инвентарь выбранного бойца: окно рисуется в строки 0–199 основного холста (над предметами боя) —
// без сплита и с ним на экране
uint8_t bt_intro;                 // 1 — брифинг закрыт: инвентарь, 2 — затем окно хода (_DATA — нули)

static void inv_open(void)
{
	inv_battle(pf_page, sel, nsold, nunits, !bt_intro);   // после брифинга — InventoryState(false)
	bv_suspend();
	marks_show(0, 0);
	UI_GO(A_PUSH, SCR_INVENTORY);
}

// Геоскейп сообщает, какая миссия начинается: развёртывание (state.h site_t.deployment),
// террейн НЛО и террейн корабля отряда; #FFFF — не задано. utype — тип НЛО (#FF — не НЛО),
// race — раса миссии (#FF — из развёртывания), crash — НЛО сбит (источники питания взрываются).
void bat_mission(uint16_t deploy, uint16_t ufo, uint16_t craft_map, uint16_t crew, uint8_t utype, uint8_t race, uint8_t crash) __banked
{
	mis_crash = crash;
	mis_utype = utype;
	mis_race = race;
	mis_deploy = deploy;
	bt_cutq = 1;
	bt_dep = st_mission(utype, deploy);  // развёртывание (по типу НЛО) — брифингу до боя (bstage.c)
	mis_ufo = ufo;
	mis_craft = craft_map;
	mis_crew = crew;
}

uint8_t bat_get(uint8_t id, sdef_t *s, wdef_t *w) __banked
{
	if (id == SCR_DEBRIEFING) return deb_get(id, s, w);
	if (id == SCR_ABORT || id == SCR_BRIEFING) return st_get(id, s, w, pf_page, bt_dep);   // bstage.c
	if (id == SCR_MEDIKIT) return md_get(s, w);                         // аптечка (bmedi.c)
	if (id == SCR_BATTLE_PAUSE) return bs_pause_get(s, w);              // меню паузы (bsave.c)
	return scr_find(tab, sizeof tab / sizeof tab[0], id, s, w);
}

void bat_text(uint8_t id, uint8_t slot, uint8_t line, char *buf) __banked
{
	if (id == SCR_DEBRIEFING) { deb_text(id, slot, line, buf); return; }
	(void)line;
	buf[0] = 0;
	if (id == SCR_UNIT_INFO) {
		if (slot) { buf[0] = slot == 1 ? '<' : '>'; buf[1] = buf[0]; buf[2] = 0; }
		return;
	}
	if (id == SCR_ABORT) { st_abort_text(slot, buf, pf_page, nsold); return; }   // по зонам (bstage.c)
	if (id == SCR_BRIEFING) { st_brief_text(slot, buf, bt_dep, mis_crew); return; }
	if (id == SCR_MEDIKIT) { md_text(slot, buf); return; }
	if (id == SCR_INFOBOX) { strcpy(buf, ui_msg); return; }
	if (id != SCR_NEXT_TURN) return;
	char a[16];
	if (slot == 0) fmt_num(a, bt_turn, 0);                              // TURN> n
	else str_copy(bt_side == FACTION_PLAYER ? STR_XCOM : STR_ALIENS, a, sizeof a);   // SIDE> ...
	str_fmt(buf, str_get(slot ? STR_SIDE : STR_TURN), a, "");
}

uint8_t bat_rows(uint8_t id, uint8_t slot) __banked
{
	if (id == SCR_DEBRIEFING) return deb_rows(id, slot);
	(void)id; (void)slot;
	return 0;
}

uint8_t bat_event(uint8_t id, uint8_t ev, uint8_t arg) __banked
{
	if (id == SCR_DEBRIEFING) return deb_event(id, ev, arg);
	if (id == SCR_MEDIKIT) return md_event(ev, arg);
	if (id == SCR_BRIEFING) {                // OK брифинга (не окна целей): в бою — сперва инвентарь и окно хода
		if (ev == EVT_OPEN && bt_cutq) {     // BriefingState::init: заставка поверх (у T'leth), потом — сам брифинг
			uint8_t c = st_brief_cut(bt_dep);
			bt_cutq = 0;
			if (c != 0xFF) { UI_GO(A_PUSH, c); return 0; }
		}
		if (st_brief_event(ev, arg, bt_dep) && !bt_intro) bt_intro = 1;
		return 0;
	}
	if (id == SCR_NEXT_TURN) {
		if (ev == EVT_BUTTON || ev == EVT_KEY) next_turn_close();
		return 0;
	}
	if (id == SCR_ACTION_MENU) { amenu_event(ev, arg); return 0; }
	if (id == SCR_INFOBOX) {                 // InfoboxState: само закрывается через 2 с, или клик/клавиша
		if (ev == EVT_OPEN) ib_t = (uint8_t)frames;
		else if (ev == EVT_DRAW)
			gfx_frame(34, 10, 261, 122, ui_color(UI_EL_INFOBOX, 0), ui_color(UI_EL_INFOBOX, 1), 9, 2);
		else if (ev == EVT_TICK) { uint8_t f = (uint8_t)frames; f -= ib_t; if (f >= 100) UI_GO(A_POP, 0); }
		else if (ev == EVT_KEY) UI_GO(A_POP, 0);
		return 0;
	}
	if (id == SCR_PRIME) { prime_event(ev, arg); return 0; }
	if (id == SCR_BATTLE_PAUSE) return 0;   // кнопки ведут в окна меню сами
	if (id == SCR_UNIT_INFO) {
		if (ev == EVT_DRAW) uinfo_draw();
		else if (ev == EVT_BUTTON) {
			if (arg == 1) UI_GO(A_POP, 0);
			else {                       // btnPrevClick / btnNextClick
				if (arg == 3) sel_next(); else sel_prev();
				ui_dirty(0);
			}
		} else if (ev == EVT_KEY && arg == KEY_ESC) UI_GO(A_POP, 0);
		return 0;
	}
	if (id == SCR_ABORT) {               // OK: finishBattle(aborted) — разбора ещё нет, просто выход
		if (ev == EVT_BUTTON && arg == 1) battle_end(1);   // finishBattle(true): разбор
		return 0;
	}
	switch (ev) {
	case EVT_MUSIC: {
		// Тема боя: роль MK_TACTIC из таблицы MUSGRP (22 §1.3), как GMTACTIC в оригинале
		uint16_t id = mus_kind(MK_TACTIC);
		if (id) mus_play(id);
		break;
	}
	case EVT_OPEN:
		bv_open();                           // список вида, холсты, сплит, курсор боя
		marks_init();                        // плитки значков замеченных (спрайты TSU)
		hud_draw(0);                         // плашки предупреждения нет
		nmarks = 0;
		// Память банка при старте не обнуляется: без этого aliens_free отдавал в пул мусорные
		// номера страниц (а с ними — каталог SD, и карта не находила своих блоков)
		aliens_reset();
		bt_stage = 0;
		globe_det_reset();                  // кэш подписей глобуса отдаёт страницы бою
		if (pf_page == PG_NONE) pf_page = pg_alloc(3, 1);   // рабочая память боя: поиск пути, таблицы, воксели
		if (pf_page == PG_NONE) { dbg_puts("battle: no pages\n"); break; }   // иначе — в страницу #FF
		// Карта миссии собирается генератором (16 §3). Пока миссии нет, террейн берётся
		// по очереди — клавиша G дальше пересобирает карту следующего террейна.
		load_gen(gen_terrain);
		if (bs_post()) { see_update(); center_on_unit(); }   // загрузка боя: сохранённое поверх сборки (bsave.c)
		break;
	case EVT_TICK: {
		if (!gen_mode || !bt_live) break;
		if (bt_intro) {                      // после брифинга (BriefingState::btnOkClick): инвентарь,
			uint8_t xc;                      //   за ним окно хода, потом бой
			if (bt_intro == 9) { bt_intro = 0; battle_end(0); break; }   // после AliensCrashState — разбор
			if (bt_intro == 1 && !st_alive(nunits, &xc)) {   // все пришельцы погибли при крушении — боя нет
				bt_intro = 9;
				st_brief_stage(2);           // AliensCrashState — второй вид окна брифинга (bstage.c)
				bv_pause();
				marks_show(0, 0);
				UI_GO(A_PUSH, SCR_BRIEFING);
				break;
			}
			if (bt_intro++ == 1) {           // InventoryState::init: юнитов с инвентарём нет (одна техника) — сразу дальше
				for (xc = 0; xc < nsold; xc++) if (inv_has(xc)) { inv_open(); break; }
				if (xc < nsold) break;
			}
			bt_intro = 0;
			bv_pause();
			marks_show(0, 0);
			UI_GO(A_PUSH, SCR_NEXT_TURN);
			break;
		}
		if (st_popup(bt_dep)) {              // окно InfoboxOK (bstage.c): о бойце или цели снесены
			bv_snapshot();
			marks_show(0, 0);
			UI_GO(A_PUSH, SCR_BRIEFING);
			break;
		}
		if (bz_u != 0xFF) {                  // берсерк: выстрел за такт, до 10; потом время 0
			bafire_t q;
			q.s.page = pf_page; q.s.cells = cells; q.s.sx = m_sx; q.s.sy = m_sy; q.s.sz = m_sz;
			q.s.shooter = bz_u; q.s.n = nunits;
			if (++bz_k > 10 || !ba_berserk(&q)) { units[bz_u].tu = 0; bz_u = 0xFF; }
			see_update();
			if (!battle_end(0)) ui_dirty(0);
			break;
		}
		if (fl_u != 0xFF && !path_n && bv_walking() == 0xFF) { units[fl_u].tu = 0; fl_u = 0xFF; ui_dirty(0); }
		if (pn_i < pn_n && !path_n && bv_walking() == 0xFF) { panic_show(); break; }   // сперва — окна паники
		if (bt_side == FACTION_HOSTILE) { ai_run(); break; }
		if (hit_pend) {                      // удар в клетку перед бойцом
			const unit_t *u = &units[sel];
			hit_pend = 0;
			shoot((uint8_t)(u->x + dir_dx[u->dir & 7]), (uint8_t)(u->y + dir_dy[u->dir & 7]));
			break;
		}
		if (turn_dir != 0xFF && nunits) {    // правая кнопка: разворот по одной восьмой,
			uint8_t i = sel;   // в конце — попытка открыть дверь
			if (move_wait) move_wait--;
			else if (units[i].dir != turn_dir) {    // шаг поворота — 1 TU (UnitTurnBState::think)
				if (!units[i].tu) { hud_warn(STR_NOT_ENOUGH_TIME_UNITS); turn_dir = 0xFF; sh_pend = 0; aim_off(); }
				else {
					units[i].tu--; wl_spot = 0; turn_to(i, turn_dir); move_wait = 0;
					if (wl_spot && !sh_pend) { wl_spot = 0; turn_dir = 0xFF; }   // abortTurn: заметил нового
				}
			}
			else if (sh_pend) { sh_pend = 0; turn_dir = 0xFF; shoot(sh_x, sh_y); }   // повернулся — выстрел
			else { door_try(&units[i], turn_dir, 1); turn_dir = 0xFF; ui_dirty(0); }
		} else if (bv_walking() != 0xFF) {   // идёт: фазы считает вид
			uint8_t i = bv_walking();
			uint8_t r = bv_walk_tick_m();
			if (r == 1) {                    // середина пути: числится в новой клетке
				unit_t *u = &units[i];
				u->x = wl_x; u->y = wl_y;
				ru_put(i);
				wl_spot = 0;
				see_update();                // шаг — пересчёт обзора (UnitWalkBState)
				bw_flush();                  // кадр середины шага и открытое обзором — разом
			} else if (r == 2) {             // следующий шаг — в том же такте, без кадра стойки
				aictx_t c;                   // бесконтактная граната рядом — взрыв, путь обрывается
				ai_ctx(&c);                  //   (UnitWalkBState.cpp:204-208; bproj.c, банк 42)
				if (bp_prox((const exreq_t *)&c, i)) {
					path_n = 0;
					see_update();
					if (!battle_end(0)) ui_dirty(0);
					break;
				}
				// замечен новый пришелец — путь обрывается, огня в ответ на этом шаге нет
				// (UnitWalkBState.cpp:202-216: новый для идущего в этот ход — bai.c ai_spotted)
				if (wl_spot) { wl_spot = 0; path_n = 0; }
				else if (react(i)) {         // шаг сделан: огонь в ответ обрывает путь
					path_n = 0;
					bv_walk_done();
					if (!battle_end(0)) ui_dirty(0);
					break;
				}
				if (path_n) step_unit();     //   (обзор — после: он может перерисовать вид)
				bv_walk_done();              // не пошёл (поворот, дверь, конец) — стойка
				see_update();
				if (!path_n) ui_dirty(0);    // путь кончился — обновить панель
			}
		} else if (path_n) {                 // идём по пути: поворот раз в несколько кадров
			if (move_wait) move_wait--;
			else { step_unit(); if (!path_n) ui_dirty(0); }   // в конце — обновить панель (UnitTurnBState: 30 мс — такт и так дольше)
		}
		if (an_on && (uint8_t)((uint8_t)frames - an_tm) >= 5) door_anim_step();   // 100 мс (Tile::animate)
		if ((uint8_t)((uint8_t)frames - bl_tm) >= 5) { bl_tm = (uint8_t)frames; marks_blink(); }   // _animTimer
		br_tick();                           // пузыри дыхания под водой (bbreath.c)
		if (hud_warn_tick()) ui_dirty(0);    // плашка исчезла — панель заново
		// прокрутка, курсор клетки, стрелка над выбранным — только в ход игрока (Map.cpp:1180)
		bv_tick(bt_side == FACTION_PLAYER ? sel : 0xFF);
		bp_tick();                           // кнопка пуска ракеты — за камерой
		break;
	}
	case EVT_DRAW:
		if (arg) break;                      // свой виджет есть и у кнопки «потратить время» — рисуем раз
		bv_draw();
		draw_panel();
		marks_on();                          // поверх боя могли открывать окно — значки снова
		break;
	case EVT_CLOSE:
		// Бой отдаёт всю свою память: карту, наборы тайлов, лист юнитов, список вида и
		// рабочую память поиска пути. Иначе геоскейпу не из чего заводить слоты кэша, и он
		// перечитывает каждый фон с карты — экран залипает (14 §todo).
		bv_close();
		marks_show(0, 0);
		aliens_free();                   // листы брони пришельцев
		vis_free();
		bat_unload();                    // наборы частей, листы бойца и курсора, генератор (bload.c)
		if (bpg_release()) sd_geo_reload();   // их страницы были GEO.PAK — пакет обратно с карты
		gen_mode = 0;
		bt_live = 0;
		nunits = 0;
		if (pf_page != PG_NONE) { pg_free(pf_page, 3); pf_page = PG_NONE; }
		path_n = 0;
		turn_dir = 0xFF;
		an_on = 0;
		// Карта боя рисуется в строки холста 200.., а там же задний буфер глобуса (globe.s,
		// BACK_Y 280): после боя геоскейп обязан нарисовать планету заново, иначе на экране
		// остаются тайлы поля боя.
		globe_invalidate();
		globe_det_reset();
		gview_reset();
		globe_prepare();                 // собрать планету в задний буфер целиком, поверх следов боя
		break;
	case EVT_BUTTON:
		if (bt_side != FACTION_PLAYER) break;   // ход пришельцев: интерфейс ждёт (BattlescapeState)
		switch (arg) {
		case 0: {                            // клик по карте
			uint8_t mk = mark_at();
			if (mk != 0xFF) {                // значок пришельца — камера на него (btnVisibleUnitClick)
				const unit_t *a = &units[marks_u[mk]];
				if (a->z != bv_level()) bv_set_level(a->z, 0);
				bv_center(a->x, a->y);
				ui_dirty(0);
				break;
			}
			if (!gen_mode || !nunits || bv_walking() != 0xFF) break;   // идёт — ждать
			uint8_t tx, ty;
			if (bt_aim && bt_action == BA_LAUNCH) {   // пуск: точки, кнопка пуска (bproj.c)
				uint8_t r = bp_click(ui_arrow_max, &tx, &ty);
				if (r == 1) aim_off();
				else if (r == 2) shoot(tx, ty);
				break;
			}
			if (!bv_cursor(&tx, &ty)) break;
			if (bt_aim) {                    // прицел: левая — выстрел, правая — отмена
				if (ui_arrow_max) aim_off(); else shoot(tx, ty);
				break;
			}
			unit_t *u = &units[sel];
			if (ui_arrow_max) {              // правая кнопка: развернуться туда и открыть дверь
				path_n = 0;
				turn_dir = dir_to((int16_t)tx - (int16_t)u->x, (int16_t)ty - (int16_t)u->y);
				move_wait = 0;
				break;
			}
			uint8_t no = unit_no(u->z, ty, tx);
			if (no && no - 1 != sel && units[no - 1].faction == FACTION_PLAYER) {   // свой — выбрать (primaryAction)
				sel = (uint8_t)(no - 1);
				path_n = 0;
				see_update();
				ui_dirty(0);
				break;
			}
			pf_req_t q = { cells, m_sx, m_sy, u->z, m_sz, u->x, u->y, tx, ty, u->tu, STEP_TU, pf_page };
			path_n = pf_find(&q, path, PATH_MAX);
			path_i = 0;
			move_wait = 0;
			break;
		}
		case 1: case 2: unit_updown(arg == 1); break;   // этаж выше / ниже (moveUpDown)
		case 20:                             // NextStop: этого больше не выбирать, следующий
			units[sel].done = 1;
			sel_next();
			break;
		case 21:                             // правой кнопкой — время выбранного бойца в ноль
			if (ui_arrow_max && bv_walking() == 0xFF) { units[sel].tu = 0; path_n = 0; ui_dirty(0); }
			break;
		case 3: { uint8_t l = bv_level(); if (l + 1 < m_sz) { bv_set_level(l + 1, 1); ui_dirty(0); } break; }
		case 4: { uint8_t l = bv_level(); if (l) { bv_set_level(l - 1, 1); ui_dirty(0); } break; }
		case 5:                              // инвентарь
			if (!inv_has(sel) || bv_walking() != 0xFF) break;   // и захваченному (hasInventory, scr_inv2.c)
			inv_open();
			break;
		case 6: center_on_unit(); ui_dirty(0); break;
		case 7: sel_next(); break;           // следующий боец
		case 10: do_kneel(); break;          // присесть и встать
		case 11: case 12: case 13: case 14:  // резерв времени — группа кнопок
			bt_reserve = (uint8_t)(arg - 11);
			ui_dirty(0);
			break;
		case 15: bt_res_kneel = !bt_res_kneel; ui_dirty(0); break;
		case 22:                             // меню паузы поверх боя (видно и карту, и панель)
			if (bv_walking() != 0xFF) break;
			bv_snapshot();
			marks_show(0, 0);
			UI_GO(A_PUSH, SCR_BATTLE_PAUSE);
			break;
		case 19:                             // характеристики выбранного бойца
		case 18:                             // прервать миссию: окно поверх карты, панель видна
		case 23:                             // мини-карта (bmmap.c): камера и этаж — заново, если сменились
			if ((arg == 19 && !nsold) || bv_walking() != 0xFF) break;
			bv_pause();                      // окно рисует в основной холст, карту не трогает
			marks_show(0, 0);
			UI_GO(A_PUSH, arg == 19 ? SCR_UNIT_INFO : arg == 18 ? SCR_ABORT : SCR_MINIMAP);
			break;
		case 16: case 17: amenu_open((uint8_t)(arg - 16)); break;   // handleItemClick
		case 9:                              // «1/2»: все этажи или только текущий
			bv_all_levels();
			ui_dirty(0);
			break;
		case 8: {                            // конец хода: время и энергия бойцов восстанавливаются,
			uint8_t list[24];                //   двери НЛО закрываются (BattlescapeGame::endTurn)
			uint8_t n = doors_close_ufo(&bmap, list, 8);
			an_on = 0;
			for (uint8_t i = 0; i < n; i++) {
				bv_cell(list[i * 3], list[i * 3 + 1], list[i * 3 + 2]);
				vis_cell(cells, list[i * 3], list[i * 3 + 1], list[i * 3 + 2], pf_page);
			}
			end_turn();
			break;
		}
		}
		break;
	case EVT_KEY: {
		// Стрелки здесь не обрабатываются: камера едет плавно, пока клавиша зажата (bv_tick)
		switch (arg) {
		case 'd': case 'D': {               // отладка: поставить бойца к первой двери
			uint8_t dx, dy, ds, l = bv_level();
			if (!gen_mode || !nunits || bv_walking() != 0xFF || !door_find(&bmap, l, &dx, &dy, &ds)) break;
			uint8_t i = sel;
			unit_t *u = &units[i];
			u->x = dx; u->y = dy; u->z = l;
			u->dir = ds == 1 ? 6 : 0;         // западная стена — лицом на запад, северная — на север
			path_n = 0;                       // вид пересоберёт center_on_unit
			ru_put(i);
			bv_sync(nunits);
			see_update();                    // (печать в отладку убрана: банк 31 полон)
			center_on_unit();
			break;
		}
		case 'j': case 'J': {               // отладка: камера на следующего пришельца; Shift+J — ещё и
			static uint8_t dbg_al;          //   выбранного бойца к нему (3 клетки, лицом к нему)
			if (nunits <= nsold) break;
			if (dbg_al < nsold || dbg_al >= nunits) dbg_al = nsold;
			unit_t *a = &units[dbg_al];
			if (arg == 'J' && nsold) {
				uint8_t i = sel;
				unit_t *u = &units[i];
				u->x = a->x + 3 < m_sx ? a->x + 3 : a->x - 3; u->y = a->y; u->z = a->z;
				u->dir = dir_to((int16_t)a->x - u->x, 0);
				ru_put(i);
				bv_sync(nunits);
				see_update();
			}
			if (a->z != bv_level()) bv_set_level(a->z, 0);
			bv_center(a->x, a->y);           // (печать в отладку убрана: банк 31 полон)
			dbg_al++;
			break;
		}
		case 'l': case 'L': lt_toggle(); see_update(); break;   // личный свет бойцов (togglePersonalLighting)
		case 'n': sel_next(); break;         // следующий боец (в оригинале TAB)
		case 'N': sel_prev(); break;         // предыдущий (в оригинале SHIFT)
		case 'g': case 'G': {
			// Собрать карту очередного террейна генератором и показать её (16 §3)
			uint8_t ok = load_gen(gen_terrain);
			dbg_puts("mapgen: terrain ");
			dbg_dec(gen_terrain);
			dbg_puts(ok ? " ok units " : " FAIL ");
			dbg_dec(nunits);
			dbg_puts("\n");
			gen_terrain++;
			ui_dirty(0);
			break;
		}
		default: return 0;
		}
		ui_dirty(0);
		break;
	}
	}
	return 0;
}
