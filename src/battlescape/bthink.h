// Решения ИИ: режимы AIModule — патруль, засада, бой, бегство (bthink.c, банк 16).
#ifndef BTHINK_H
#define BTHINK_H

#include <stdint.h>
#include "bai.h"

// Режимы (AIModule.h AIMode) — в памяти банка 16 по юниту, помнятся между ходами
#define TH_PATROL 0
#define TH_AMBUSH 1
#define TH_COMBAT 2
#define TH_ESCAPE 3
// Оружие юнита (think :150-213): _rifle — огнестрельное с патронами, _melee — ближнего боя
#define TH_RIFLE  1
#define TH_MELEE  2
// Как идти по пути решения
#define TH_FINAL  1            // последнее действие юнита в этот ход (BattleAction::finalAction)
#define TH_HIDE   2            //   и в конце — разворот на 180° (setHiding, postPathProcedures :510)
#define TH_DESP   4            // новые цели путь не обрывают (desperate; разбег ближнего боя — charging)

typedef struct {
	uint8_t canatk;            // от bai.c: атака возможна сейчас (setupAttack нашёл действие)
	uint8_t tg;                //   ближайшая видимая цель (selectNearestTarget), #FF — нет
	uint8_t wpn;               //   TH_RIFLE | TH_MELEE
	uint8_t snap;              //   цена выстрела навскидку (_reachableWithAttack)
	uint8_t moved;             //   сколько раз уже шёл в этот ход
	uint8_t nvis;              //   видимых известных врагов (_visibleEnemies)
	uint8_t mode;              // решение: TH_*; TH_COMBAT — bai.c атакует
	uint8_t face;              //   куда повернуться в конце пути (#FF — никуда)
	uint8_t fl;                //   TH_FINAL, TH_HIDE, TH_DESP
	uint8_t ag;                // от bai.c: агрессия (units aggression) — резерв времени патруля
} think_t;

// Начало боя: все патрулируют (конструктор AIModule)
void ai_think_init(void) __banked;
// Решение юнита a (пришелец, мирный, боец под контролем): путь (шаги до max — в буфер на стеке
// вызывающего) для патруля, засады и бегства; 0 — не идти. В q — режим и как идти
uint8_t ai_think(const aictx_t *c, uint8_t a, think_t *q, uint8_t *path, uint8_t max) __banked;
// Сценарии: байт 3D:3F28 (память банка 16) — режим TH_* + 1 вместо выбора, на одно решение;
// режимы юнитов — 3D:3F00 + номер; цель разбега (BattleUnit::_charging, #FF — нет) — 3D:3F38 + номер
#define TH_CHG_FAR FAR(0x3D, 0x3F38)      // страница банка 16 (map.h PG_BANK16)

// Внутреннее bthink.c / bcover.c: разведка юнита на одно решение (на стеке ai_think)
#include "vision.h"
#define TH_STEP   4                       // цена шага, когда у пола она не задана
#define TH_WIN    10                      // запас окна волны: узлы засады — в 10 клетках (:611)
#define K_KNOWN   1                       // цель известна (validTarget: turnsSinceSpotted <= intelligence)
#define K_XCOM    2                       //   и из бойцов X-COM (_targetFaction): они «видят» клетки
typedef struct {
	const aictx_t *c;
	vu_t v[MAX_BUNITS];
	uint8_t kn[MAX_BUNITS];               // K_*
	unit_t u;
	uint8_t a, known, kx, vis, spot, close, wave, cheat;   // wave — в таблицах поиска пути волна вокруг юнита
} th_t;
// Бегство (setupEscape): клетка в xy; 0 — нет. Засада (setupAmbush): x, y, разворот (#FF — нет); 0 — нет
uint8_t cv_escape(th_t *t, uint8_t *xy) __banked;
uint8_t cv_ambush(th_t *t, uint8_t snap, uint8_t *res) __banked;
// Точка выстрела (findFirePoint): x, y, лицом к цели; 0 — нет
uint8_t cv_fire(th_t *t, uint8_t snap, uint8_t *res) __banked;
#endif
