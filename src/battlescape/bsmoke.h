// Огонь и дым в бою (bsmoke.c, банк 17): список горящих и дымящих клеток, юниты в огне
#ifndef BSMOKE_H
#define BSMOKE_H

#include <stdint.h>

// Запись списка (для отрисовки и сохранения): клетка, огонь (ходов), дым (0..15+), наложения | сдвиг кадра
#define FS_SIZE 6

void fs_reset(uint8_t page) __banked;        // вход в бой: ничего не горит
uint8_t fs_count(void) __banked;             // клеток в списке
uint8_t fs_at(uint8_t k, uint8_t *e) __banked;   // запись k (FS_SIZE байт); 0 — нет
// Дым для обзора: клетки без огня с дымом от 3 по 3 байта (x, y, z | дым / 3 << 3), до max; вернёт число
uint8_t fs_vis(uint8_t *d, uint8_t max) __banked;
uint8_t fs_fire_at(uint8_t x, uint8_t y, uint8_t z) __banked;   // в клетке огонь (Tile::getFire)
// Клетка (x, y, z) задета взрывом типа type (TileEngine::explode): DT_SMOKE — дым, DT_IN — огонь и
// поджог юнита в ней; прочие — ничего
void fs_explode(uint8_t x, uint8_t y, uint8_t z, uint8_t type) __banked;
// Начало хода X-COM (SavedBattleGame::prepareNewTurn): огонь и дым расходятся и гаснут, бьют стоящих
// в клетках (выбывшие — ba_kill); n — юнитов. 1 — список был (вид перерисовать)
uint8_t fs_turn(uint8_t n) __banked;
// Начало хода стороны юнита u (BattleUnit::prepareNewTurn): горит — ход огня долой, вернёт потерю
// здоровья (5..10 · модификатор DT_IN брони armor)
uint8_t fs_burn(uint8_t u, uint16_t armor) __banked;
uint8_t fs_burning(uint8_t u) __banked;
void fs_ufb(uint8_t *d) __banked;            // кто горит — бит на юнита (MAX_BUNITS / 8 байт)      // сколько ходов ещё горит
// Удар огня взрыва по юниту (FIRE_DAMAGE_RANGE 5..10 · модификатор DT_IN брони armor, без брони)
uint8_t fs_firehit(uint16_t armor) __banked;
// SPECAB_BURNFLOOR (specab 2, 3): юнит u поджигает клетку силой power — шаг (1) и цель удара (15)
void fs_burnfloor(uint8_t u, uint8_t x, uint8_t y, uint8_t z, uint8_t power) __banked;

#endif
