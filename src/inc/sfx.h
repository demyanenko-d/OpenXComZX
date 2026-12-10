// Звуковые эффекты (11_sound.md «Эффекты»): звуки — наборы OpenXcom (GEO.CAT — интерфейс и воздушный
// бой, BATTLE.CAT — бой, у TFTD под водой BATTLE2.CAT), номер звука — как в правилах (fireSound и пр.).
// Запуск — src/kernel/sfx.c (банк 12), вывод — кадровое прерывание (src/kernel/win0/sfx_s.s).
#ifndef SFX_H
#define SFX_H

#include <stdint.h>

#define SFX_GEO     0
#define SFX_BATTLE  1
#define SFX_BATTLE2 2

// Номера служебных звуков (Mod.cpp:1092-1122, constants) — порядок ресурса SFXCONST (SoundFx.cs)
#define SC_DOOR          0
#define SC_SLIDING_DOOR  1
#define SC_SLIDING_CLOSE 2
#define SC_SMALL_EXPL    3
#define SC_LARGE_EXPL    4
#define SC_ITEM_DROP     5
#define SC_ITEM_THROW    6
#define SC_ITEM_RELOAD   7
#define SC_WALK          8
#define SC_FLYING        9
#define SC_BUTTON        10
#define SC_POPUP0        11
#define SC_UFO_FIRE      14
#define SC_UFO_HIT       15
#define SC_UFO_CRASH     16
#define SC_UFO_EXPLODE   17
#define SC_ICPT_HIT      18
#define SC_ICPT_EXPLODE  19

void sfx_init(void) __banked;                  // чип и каналы по режиму звука (opt.sound); тишина
void sfx_play(uint8_t set, int16_t id) __banked;   // звук id набора set (< 0 — нет)
void sfx_const(uint8_t set, uint8_t k) __banked;   // служебный звук SC_* набора set
void sfx_stop(void) __banked;                  // заглушить все эффекты
// Бой (Mod::getSoundByDepth): у TFTD под водой (глубина > 0) — набор BATTLE2.CAT, иначе BATTLE.CAT;
// номер — как в правилах / служебный SC_*
void sfx_bat(int16_t id) __banked;
void sfx_batc(uint8_t k) __banked;
void sfx_batk(uint8_t k, uint8_t add) __banked;   // служебный SC_* + add (шаги: WALK_OFFSET + 2 · пол + 0/1)
// Глубина боя (BattlescapeGenerator::setDepth): 0 — суша; задаёт загрузка миссии (bload.c), вне боя — 0
void sfx_depth(uint8_t d) __banked;
uint8_t bat_depth(void) __banked;        // глубина боя (графика: подводные кадры, частицы пуль)
// Панорама следующего звука (Map::getSoundAngle): клетка x, y карты боя -> канал A / B / C по положению
// на экране (стерео ABC); действует на один ближайший sfx_*
void sfx_at(uint8_t x, uint8_t y) __banked;

#endif
