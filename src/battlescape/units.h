// Бойцы миссии из состояния кампании (units.c, банк поиска пути: банк боя переполнен).
#ifndef BAT_UNITS_H
#define BAT_UNITS_H

#include <stdint.h>
#include "far.h"

// Боец на карте: клетка и показатели, как их берёт BattleUnit оригинала из солдата базы
typedef struct { uint8_t x, y, z, tu, hp, en, mor, sol; } cunit_t;   // sol — запись солдата (#FF — нет)

// Боец экрана боя (scr_battle.c, память банка 28): клетка, направление, жив, на колене, показатели
#define MAX_UNITS 12            // бойцов X-COM
#define MAX_BUNITS 40           // юнитов миссии всего (бойцы, пришельцы, мирные)
#define FACTION_PLAYER  0
#define FACTION_HOSTILE 1
#define FACTION_NEUTRAL 2
typedef struct {
	uint8_t x, y, z, dir, alive, kneel;
	uint8_t tu, tu_max, hp, hp_max, en, mor;
	uint8_t faction;           // FACTION_* (BattleUnit::_faction)
	uint8_t sheet;             // 0 — лист бойца X-COM по частям, иначе собранный лист (loader.h TL_ASH)
	uint8_t size;              // клеток по стороне (Armor::getSize)
	uint8_t rank;              // ранг пришельца (alienRank) — по нему узлы расстановки
	uint8_t en_max, stun;
	uint8_t armor[5];          // броня: спереди, слева, справа, сзади, снизу (BattleUnit::_currentArmor)
	uint8_t reactions, firing, throwing, strength, bravery, psi_str, psi_skill, melee;
	uint8_t fly;               // movementType: 1 — летает (MT_FLY)
	uint16_t type;             // units (пришельцы, мирные), #FFFF — боец X-COM
	uint8_t seen;              // виден стороне X-COM
	uint16_t node;             // узел маршрута, на котором поставлен (#FFFF — нет)
	uint8_t en_rec;            // энергии за ход (BattleUnit::recoverTimeUnits)
	uint8_t sol;               // запись солдата кампании (имя, звание, снаряжение), #FF — нет
	uint8_t hand;              // активная рука: 1 — правая (BattleUnit::_activeHand)
	uint8_t done;              // «больше не выбирать» в этот ход (_dontReselect, кнопка NextStop);
	                           //   у погибшего не-бойца — 1, если убил X-COM (BattleUnit::killedBy);
	                           //   у выбывшего бойца U_MIA — пропал без вести (оставлен при прерывании)
	uint8_t h_stand, h_kneel;  // рост стоя и на колене (standHeight, kneelHeight) — воксели
	uint16_t armor_rule;       // правило armors: маски вокселей, модификаторы урона (#FFFF — нет)
	uint8_t dset;              // пришелец: запись data развёртывания (её itemSets), #FF — нет
	uint8_t ilevel;            //   уровень предметов (alienItemLevels[месяц][случайный])
	                           // снаряжение берёт их из копии расстановки (TV_AUNITS): в бою оба
	                           // байта — узел цели патруля ИИ (U_TONODE, AIModule::_toNode)
	uint8_t h_float;           // парение (floatHeight) — воксели; в росте учитывается всегда
} unit_t;
#define U_TONODE(u) (*(uint16_t *)&(u)->dset)   // #FFFF — цели нет
// Техника с башней (X-COM, bhwp.c): h_kneel = U_TURRET | поворот башни от корпуса (0..7) — техника не встаёт на колено, рост на колене у всех < 128. Корпус поворачивается — башня с ним
// (BattleUnit::turn), выстрел поворачивает только башню (lookAt(target, turret)); рисует bsprite.c
#define U_TURRET 0x80
#define U_MIA 0xAA                 // done бойца: пропал без вести (STR_XCOM_OPERATIVES_MISSING_IN_ACTION)
// Рост юнита сейчас (BattleUnit::getHeight + getFloatHeight)
#define UNIT_H(u) ((uint8_t)(((u)->kneel ? (u)->h_kneel : (u)->h_stand) + (u)->h_float))
_Static_assert(sizeof(unit_t) == 48, "unit_t");
// Юниты миссии (MAX_BUNITS записей) — в памяти банка экрана боя: scr_battle.c units[] с #B880,
// банк 31 — страница #4E (tools/build.ps1). Другие банки (bact.c) берут их дальним доступом, пока
// их зовёт экран боя (его код стоит, данные — те же)
#define UNITS_FAR  FAR(0x4E, 0x3880)

// Загрузка миссии для экрана боя (bload.c): генератор карты, наборы частей, листы бойца и
// курсора, отряд, стрелка выбранного. Таблицы — в рабочей странице (loader.h TL_*), экран
// переносит их к себе. Банк боя 28 переполнен — загрузка живёт здесь.
typedef struct {
	uint16_t terrain, deploy, ufo, craft, crew;   // миссия (#FFFF — не задано: бой отладочный)
	uint8_t page;                                 // рабочая страница боя (вторая — page + 1)
	uint8_t sx, sy, sz, nparts, ndoors, nunits;   // результат
	uint8_t cx, cy, cw, cl, cbase;                // корабль отряда: прямоугольник, первая часть
	far_t cells;
} bload_t;
uint8_t bat_load(bload_t *q) __banked;          // 1 — карта собрана
void bat_unload(void) __banked;                 // отдать страницы наборов, листов и генератора

// Что нужно знать о миссии, чтобы высадить отряд
typedef struct {
	far_t cells;            // клетки карты (4 байта на клетку)
	uint8_t sx, sy;         // размер карты в клетках
	uint8_t cx, cy, cw, cl; // прямоугольник корабля на карте (cw == 0 — корабля нет)
	uint8_t part_min;       // с какого номера идут части корабля: по его полу ищутся места
	uint16_t craft;         // корабль миссии (#FFFF — бой отладочный, экипажа нет)
	uint8_t debug_n;        // сколько фигур ставить в отладочном бою
} crew_req_t;

// Высадить отряд: клетки и показатели в out, вернёт число бойцов.
// out — буфер вызывающего на стеке: страница банка вызывающего при вызове отключена.
uint8_t crew_deploy(const crew_req_t *q, cunit_t *out, uint8_t max) __banked;


#endif
