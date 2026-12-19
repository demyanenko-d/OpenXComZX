// Описания окон боя (scr_battle.c, вынесены в банк 13: банк 31 полон): карта и панель ICONS, окно хода, InfoboxState,
// меню действий и взвода, окно характеристик. scr_find копирует описание в S/W ядра (Win0) — таблица может жить в любом банке.
#include <stdint.h>
#include "ui.h"
#include "scrdef.h"
#include "screens.h"
#include "res_ids.h"
#include "str_ids.h"
#include "ui_ids.h"
#include "input.h"
#include "bscr.h"

#define VIEW_H     144               // окно карты (scr_battle.c); ниже — панель ICONS (56 строк)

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

uint8_t bat_tab(uint8_t id, sdef_t *s, wdef_t *w) __banked
{
	return scr_find(tab, sizeof tab / sizeof tab[0], id, s, w);
}
