// Предметы боя (bitems.c, банк 33): BattleItem оригинала в виде inv_t кампании — у кого
// (юнит или земля), где (секция invs и клетка), что, вставленная обойма и патроны в ней.
#ifndef BITEMS_H
#define BITEMS_H

#include <stdint.h>

#define BI_MAX     256
#define BI_GROUND  0xFE        // owner: лежит на земле, клетка (x, y, z)
#define BI_NONE    0xFF        // owner: запись свободна
#define BI_DROP    0xFE        // slot лежащего: упало в бою (вещи убитого, труп) — не груз корабля
typedef struct {
	uint8_t owner, slot, x, y; // юнит (или BI_GROUND / BI_NONE); секция invs и клетка в ней
	uint16_t item, ammo;       // правило items; вставленная обойма (#FFFF — нет)
	uint8_t rounds, z;         // патронов (в оружии — в его обойме; у гранаты — таймер + 1, 0 — не
                               // взведена: BattleItem::_fuseTimer); этаж — для лежащего на земле
} bitem_t;

// BattleType (RuleItem.h)
#define BT_NONE     0
#define BT_FIREARM  1
#define BT_AMMO     2
#define BT_MELEE    3
#define BT_GRENADE  4
#define BT_PROXIMITYGRENADE 5
#define BT_MEDIKIT  6

// Снаряжение отряда: sol[i] — запись солдата кампании юнита i (#FF — нет). Предметы бойцов —
// копия их раскладки inv_t (placeItemByLayout); бойцу без раскладки в отладочном бою — винтовка
// с обоймой в правую руку. page — рабочая страница боя. Вернёт число предметов.
uint8_t bi_crew(uint8_t page, const uint8_t *sol, uint8_t n) __banked;
// После боя: вещи выживших бойцов — в их записи inv_t кампании (раскладка и расход)
void bi_save(uint8_t page, uint8_t n) __banked;
// Следующая фаза миссии: остаются вещи n бойцов, добавляются предметы новых пришельцев
uint8_t bi_stage(uint8_t page, uint8_t n) __banked;
// Предмет в руке юнита (right — правая): номер записи + 1 (0 — пусто), копия в *out
uint16_t bi_hand(uint8_t page, uint8_t unit, uint8_t right, bitem_t *out) __banked;
// Граната юнита не в руках (BattleUnit::getGrenadeFromBelt: любая в инвентаре) при свободной руке:
// правило items (#FFFF — нет или обе руки заняты); hand не 0 — взять её в руку (левую, иначе правую),
// в *hand — какую (1 — правая)
uint16_t bi_grenade(uint8_t page, uint8_t unit, uint8_t *hand) __banked;
// Выстрел: патрон из обоймы оружия в руке (BattleItem::spendBullet); вернёт, сколько осталось
uint8_t bi_spend(uint8_t page, uint8_t unit, uint8_t right) __banked;
void bi_used(uint8_t n) __banked;               // записей занято не меньше n
uint8_t bi_count(void) __banked;                // записей занято
void bi_hands(uint8_t page, uint8_t n) __banked; // оружие в руках n бойцов — кадры заново

#endif
