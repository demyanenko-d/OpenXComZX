// Эффекты боя на экране (bfx.c, банк 42): полёт пули частицами и вспышка попадания, полёт брошенного,
// площадной взрыв (кадры X1.PCK), камера за снарядом. Показ — на чистом фоне (bfxv.c).
#ifndef BFX_H
#define BFX_H

#include <stdint.h>
#include "res.h"

#define PART_N   35                      // частиц на пулю (Map::BULLET_SPRITES)
#define HIT_N    10                      // кадров вспышки пули (Explosion::BULLET_FRAMES)
#define MELEE_N  4                       // кадров удара (Explosion::HIT_FRAMES, HIT.PCK)
#define FXH_MELEE 0x4000                 // ключ слота TV_FXH: удар (meleeAnimation HIT.PCK), не вспышка
#define FXB_SIZE (2 + 2 * PART_N * TE_SIZE)   // слот TV_FXB: ключ и кадры частиц с тенями (loader.h)
#define FXH_SIZE (2 + HIT_N * TE_SIZE)        // слот TV_FXH: ключ и кадры вспышки

// Что летит и как вспыхивает (bfx.c fx_params): кадр пули, вспышка, скорость, explosionSpeed, площадной ли
typedef struct { int16_t bs, anim; uint8_t speed, es, aoe; int16_t fsnd, hsnd; } fxp_t;   // звуки выстрела и попадания
void fx_params(const rtab_t *t, uint16_t weapon, uint16_t ammo, fxp_t *p) __banked;
// Кадр FLOOROB fs (на полу и в полёте) — запись для блита te; 0 — нет места
uint8_t fl_frame(uint8_t page, int16_t fs, uint8_t *te) __banked;
void fl_shade(uint8_t page, const uint8_t *te, uint8_t *sh) __banked;   // тень брошенного — кадр тёмным (castedShade)

// Кадры частиц и вспышек для оружия в руках n первых юнитов (бойцы и пришельцы) — в страницу
// TV_FXPG; зовётся при загрузке миссии после раскладки снаряжения
void fx_build(uint8_t page, uint8_t n) __banked;

// Выстрел (на стеке вызывающего): откуда и куда (воксели), оружие и обойма (#FFFF — нет), стрелок
// (камера идёт за пулей, если снаряд виден отряду: ход X-COM или стрелок замечен), этажей карты
typedef struct {
	uint8_t page, shooter, sz;
	int16_t ox, oy, oz, ex, ey, ez;
	uint16_t weapon, ammo;
} fxshot_t;

// Пуля летит от ox.. до ex.. (Projectile::move, Map::drawTerrain), потом вспышка попадания
// (ExplosionBState, SMOKE.PCK); возвращается, когда анимация кончилась
void fx_shot(const fxshot_t *q) __banked;

// Удар предметом item в точку (vx, vy, vz) — воксели (MeleeAttackBState: ExplosionBState cosmetic): кадры
// meleeAnimation HIT.PCK со сдвигом (-15, -25), шаг max(1, 50 - 10 · explosionSpeed) мс; 0 — кадров нет
uint8_t fx_melee(uint8_t page, int16_t vx, int16_t vy, int16_t vz, uint16_t item) __banked;   // bfx.c
// Кадры слота TV_FXH с ключом key в точке (вокселях): nf кадров, сдвиг вверх dy (bfly.c); 0 — слота нет
uint8_t fx_hit(uint8_t page, int16_t ex, int16_t ey, int16_t ez, int16_t key, uint8_t es, uint8_t nf, uint8_t dy) __banked;

// Гибель юнита unit: его предметы и труп (armors corpseBattle, у крупного — по четверти на клетку)
// на пол клеток (x, y, z) записями bitem_t (BI_DROP); виду — перечитать (bv_sync) и перерисовать
void fl_corpse(uint8_t page, uint8_t unit, uint8_t x, uint8_t y, uint8_t z, uint8_t size, uint16_t armor) __banked;

// Предмет — запись bitem_t i — на пол клетки (упал в бою: BI_DROP); виду — перечитать (bv_sync)
void fl_drop(uint8_t page, uint16_t i, uint8_t x, uint8_t y, uint8_t z) __banked;
// Предметы на полу заново по записям (что-то с земли исчезло); виду — перечитать (bv_sync)
void fl_rebuild(uint8_t page) __banked;

// Брошенный предмет (на стеке вызывающего): точка вылета и дуга (bfire.h throw_t), что летит, кто бросил,
// этажей карты
typedef struct {
	uint8_t page, shooter, sz;
	int16_t ox, oy, oz, dx, dy, dz;
	uint16_t r16, z16, n, item;
} fxthrow_t;

// Полёт брошенного по дуге; возвращается, когда долетел
void fx_throw(const fxthrow_t *q) __banked;

// Площадной взрыв на экране (вид уже на месте взрыва): облака X1.PCK с кадра start в точке (x, y, z)
// (воксели) мощностью power, перед ними кадр вспышки
void fx_blast(uint8_t page, int16_t x, int16_t y, int16_t z, uint16_t power, int16_t start) __banked;

// Камера выстрела игрока (BattleAction::cameraPosition): FC_SAVE — запомнить перед выстрелом, FC_BACK —
// вернуть после пули или броска (если запомнена), FC_DROP — забыть (ракета с несколькими точками, конец)
#define FC_SAVE 0
#define FC_BACK 1
#define FC_DROP 2
void fx_cam(uint8_t op) __banked;

#endif
