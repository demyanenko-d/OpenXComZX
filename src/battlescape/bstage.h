// Фазы миссии (bstage.c, банк 32): многофазные развёртывания TFTD (судно, колония, Т'лет —
// alienDeployments.nextStage; BattlescapeState::finishBattle, BattlescapeGenerator::nextStage) и
// развёртывание по типу НЛО (вынесено из банка 31 — он полон).
#ifndef BSTAGE_H
#define BSTAGE_H

#include <stdint.h>

#define SPECIAL_END_POINT 13       // SpecialTileType END_POINT (Mod/MapData.h): зона выхода в фазу

// Развёртывание НЛО типа utype — то, что называется как сам НЛО (alienDeployments STR_SMALL_SCOUT
// и т. п., BattlescapeGenerator::run: getDeployment(ufo->getRules()->getType())); #FFFF — нет
uint16_t st_ufo_deploy(uint8_t utype) __banked;
// Начало хода стороны (BattleUnit::prepareNewTurn -> recoverTimeUnits): время, энергия, выбор;
// смертельные раны бойцов — минус здоровье, время (ноги) и энергия (торс); умерший — со сцены
void st_side_prepare(uint8_t side, uint8_t n, uint8_t page) __banked;
// Живых пришельцев (вернёт) и бойцов X-COM (*xc) — конец боя (checkForCasualties)
uint8_t st_alive(uint8_t n, uint8_t *xc) __banked;
// Следующая фаза развёртывания dep (#FFFF — нет)
uint16_t st_next(uint16_t dep) __banked;
// Живых бойцов (из nsold) на полу END_POINT (BattleUnit::isInExitArea(END_POINT)); page — рабочая.
// drop — прервали в следующую фазу: оставшиеся вне зоны выбывают (goToTimeOut) — пропали без вести
uint8_t st_exit(uint8_t page, uint8_t nsold, uint8_t drop) __banked;

// Окно AbortMissionState (SCR_ABORT; вынесено из банка 31): раскладка — по тому, есть ли зона
// выхода; тексты DYN(0..2) — бойцы в корабле (у входа), снаружи, в зоне выхода
#include "ui.h"
void st_abort_text(uint8_t slot, char *buf, uint8_t page, uint8_t nsold) __banked;
// Зона клетки юнита i (BattleUnit::isInExitArea): 0 — корабль (у карты без корабля — START_POINT),
// 1 — снаружи, 2 — END_POINT
uint8_t st_zone(uint8_t page, uint8_t i) __banked;
// Части НЛО на карте (DebriefingState.cpp:1378-1392): число частей клеток (пол, стены, объект) со
// specialType 2..15 — в cnt[16] (буфер вызывающего на стеке)
void st_specials(uint8_t page, uint16_t *cnt) __banked;
// Частей (пол, стены, объект) с targetType type на карте (setupObjectives); первая клетка — в at[3]
uint16_t st_objcount(uint8_t page, uint8_t type, uint8_t *at) __banked;
// Строки разбора «части НЛО» (как dstat_t bdeb.c) — в out (до max), вернёт их число; предметы —
// на склад базы корабля craft; части с targetType skip (nonRecoverType — objectiveType развёртывания)
// не берутся
typedef struct { uint16_t str; uint8_t qty; int16_t score; } strow_t;
uint8_t st_recovery(uint8_t page, uint8_t ufo, uint16_t craft, strow_t *out, uint8_t max, uint8_t skip) __banked;
// Живые пленные (DebriefingState::recoverAlien, bloot.c): st_live_reset — места в камерах базы корабля craft (как у
// st_recovery; оборона базы — #80 | база);
// st_live — оглушённый юнит i вида type: 1 — в камеру (очки — в *v), 0 — мест нет или живого предмета нет (труп);
// st_live_item — его живой предмет, если взят в камеру (#FFFF — нет)
void st_live_reset(uint16_t craft) __banked;
uint8_t st_live_none(void) __banked;     // был пленный, а камер нет (окно над разбором); сбрасывает
// Перевооружение корабля после боя кампании (recoverItems / reequipCraft, bloot.c): вещи отряда с земли (field — поле за
// отрядом, иначе только в корабле) и уцелевшая техника — на склад базы, груз и техника — со склада заново; вернёт
// записей недостачи (ReequipStat)
uint8_t st_reequip(uint8_t page, uint8_t nsold, uint8_t craft, uint8_t field) __banked;
// Строка row списка недостачи для окна CannotReequipState: предмет, сколько, корабль (buf — Win1 или стек)
void st_rq_row(uint8_t row, uint8_t craft, char *buf) __banked;
// Повышения званий по всему составу (SavedGame::handlePromotions, bloot.c)
void st_promotions(void) __banked;
uint8_t st_live(uint8_t i, uint16_t type, int16_t *v) __banked;
uint16_t st_live_item(uint8_t i, uint16_t type) __banked;
// Окно BriefingState (SCR_BRIEFING) развёртывания dep: тексты DYN(0..3) — заголовок, цель корабля
// craft, корабль, брифинг. st_brief_stage(1) — брифинг следующей фазы поверх боя (OK — назад в бой),
// 0 — перед боем (OK — бой)
void st_brief_stage(uint8_t on) __banked;
// Окно «Hidden Movement» поверх места карты (вынесено из банка 31)
void st_hidden_draw(void) __banked;
// Окна SCR_ABORT и SCR_BRIEFING: раскладка (page — рабочая страница боя, dep — развёртывание)
uint8_t st_get(uint8_t id, sdef_t *s, wdef_t *w, uint8_t page, uint16_t dep) __banked;
// Начало миссии с геоскейпа: развёртывание (у НЛО — по его типу), брифинг — перед боем
uint16_t st_mission(uint8_t utype, uint16_t deploy) __banked;
void st_brief_text(uint8_t slot, char *buf, uint16_t dep, uint16_t craft) __banked;
// 1 — нажата кнопка брифинга (не окна целей: после него бой идёт дальше без инвентаря)
uint8_t st_brief_event(uint8_t ev, uint8_t arg, uint16_t dep) __banked;
// Окно InfoboxOKState (вид SCR_BRIEFING) — 1, если пора открыть: сначала окна о бойцах (без сознания,
// умер от ран — bdie.c ba_msg, текст в ui_msg), затем снесены цели миссии — objectivePopup (после окна
// хода; bexpl.c ex_obj_pop)
uint8_t st_popup(uint16_t dep) __banked;
uint8_t st_brief_cut(uint16_t dep) __banked;   // заставка перед брифингом: экран слайдов или #FF

#endif
