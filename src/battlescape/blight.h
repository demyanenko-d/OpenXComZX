// Свет в бою (blight.c, банк 41, страница #0D): тень миссии и карта света местности — порт
// TileEngine::calculateSunShading / calculateTerrainLighting / addLight и Tile::getShade
// (REF/OpenXcom/src/Battlescape/TileEngine.cpp:72-221, Savegame/Tile.cpp:423-456). План —
// project_docs/25_battle_next_plans.md §4.
//
// Модель света в 2D (ровно как в оригинале): addLight пишет один свет во все этажи, от этажа зависит
// только солнце под крышей. Карта — страница пула: LT_LS — свет местности (байт на клетку x, y:
// MCD.Light_Source пола и объекта любого этажа), LT_RT — верхний этаж с крышей над столбцом
// (пол или объект, держащий обзор сверху; 0 — нет). Номер клетки — y * sx + x.
#ifndef BLIGHT_H
#define BLIGHT_H

#include <stdint.h>

#define LT_LS 0x0000           // свет местности, 0..15 (до 80 x 80 = 6400 байт)
#define LT_RT 0x2000           // этаж крыши над столбцом

// Что нужно видимости (vision.c, банк 40): тень миссии, страница карты, личный свет бойцов.
// Структура — на стеке вызывающего: память банка 41 ему не видна.
typedef struct {
	int8_t g;                  // SavedBattleGame::_globalShade: 0 — день, 15 — ночь (-1 — фаза без своей)
	uint8_t pg;                // страница карты света (PG_NONE — нет: свет местности 0)
	uint8_t pers;              // TileEngine::_personalLighting (клавиша L)
} lt_info_t;

// Тень места миссии на глобусе (Globe::getPolygonTextureAndShade, Globe.cpp:1826-1837) по
// времени ST — геоскейп зовёт перед высадкой (ConfirmLandingState -> setWorldShade); ST в Win3.
// lon, lat — старшие слова geo_t. Возвращает 0..15 и запоминает её для боя.
uint8_t lt_world_at(uint16_t lon, int16_t lat) __banked;
// Тень миссии (развёртывание dep: своя shade или с глобуса; следующая фаза — всегда своя) и
// карта света собранной карты; page — рабочая страница боя (свойства частей)
void lt_build(uint8_t page, uint16_t dep, uint8_t stage) __banked;
void lt_free(void) __banked;
void lt_info(lt_info_t *o) __banked;
// Клавиша L: личный свет бойцов (TileEngine::togglePersonalLighting) — вернёт новое значение
uint8_t lt_toggle(void) __banked;
// Для сценариев (память банка 41, страница #0D): тень миссии — 0D:3F00, источников света
// местности — 0D:3F04, клеток со светом местности ≥ 6 (видно дальше 9 клеток) — слово 0D:3F06

#endif
