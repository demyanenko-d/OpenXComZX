// Генератор наземной миссии (mapgen.c): собирает карту из блоков террейна по mapScript.
#ifndef MAPGEN_H
#define MAPGEN_H

#include <stdint.h>
#include "far.h"

// Собрать карту: terrain — номер в таблице TERRAINS, mods — сторона поля в модулях 10x10,
// levels — этажей. 1 — получилось; карта лежит в выделенных страницах (mapgen_cells).
uint8_t mapgen_run(uint16_t terrain, uint8_t mods, uint8_t levels) __banked;
// Корабль отряда и НЛО: номера террейнов (#FFFF — не ставить). Скрипт террейна сам решает,
// где их разместить (команды addCraft/addUFO).
void mapgen_set_extra(uint16_t craft, uint16_t ufo) __banked;
// revealedFloors собранной карты: маска этажей на модуль 10x10, out[y * 8 + x] (64 байта);
// вернёт сторону поля в модулях
uint8_t mapgen_reveal(uint8_t *out) __banked;
// Развёртывание миссии: размер поля, этажи и террейн (#FFFF — список пуст)
uint16_t mapgen_deploy(uint16_t dep, uint8_t *mods, uint8_t *levels) __banked;
// Глубина миссии: 0 — суша (развёртывание dep или #FFFF, террейн карты terr)
uint8_t mapgen_depth(uint16_t dep, uint16_t terr) __banked;
uint16_t mapgen_find_kind(uint8_t kind) __banked;
uint16_t mapgen_kind_nth(uint8_t kind, uint8_t n) __banked;   // n-я карта этого вида   // 1 — корабль X-COM, 2 — НЛО (#FFFF нет)
void mapgen_craft(uint8_t *x, uint8_t *y, uint8_t *w, uint8_t *l, uint8_t *base) __banked;   // место корабля
void mapgen_free(void) __banked;         // отдать страницы карты обратно в пул
void mapgen_used(uint8_t *mask) __banked;   // 32 байта: какие части попали на карту

uint16_t mapgen_sx(void) __banked;
// Узлы маршрутов карты (RMP блоков, BattlescapeGenerator::loadRMP): где лежат и сколько
typedef struct {
	uint8_t x, y, z;           // клетка (x = #FF — пустышка: узел был вне своего блока)
	uint8_t type, rank, flags, reserved, priority;   // Node: тип (1 летающим, 2 малым), ранг (NodeRank)
	uint8_t seg, pad;          // сегмент — блок, из которого узел
	uint16_t link[5];          // номера связанных узлов; #FF00 | v — особые (255 нет, 251..254 — край)
} bnode_t;
#define NODE_MAX   800         // в странице по 20 байт
#define NT_DANGEROUS 0x04      // Node::TYPE_DANGEROUS: рядом погиб пришелец — патруль не идёт (bdie.c)
uint16_t mapgen_nodes(far_t *where) __banked;
uint16_t mapgen_sy(void) __banked;
uint8_t mapgen_sz(void) __banked;
far_t mapgen_cells(void) __banked;
// Наборы MCD террейна по порядку (нужны, чтобы собрать таблицу частей и тайлсет)
uint8_t mapgen_sets(uint16_t *set, uint16_t *tset, uint8_t *count) __banked;

#endif
