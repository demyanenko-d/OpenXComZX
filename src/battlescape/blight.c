// Свет в бою (банк 41, страница #0D): тень миссии и карта света местности (blight.h).
//
// Тень миссии (SavedBattleGame::_globalShade) — от места на глобусе: Globe::getPolygonTextureAndShade
// (Globe.cpp:1826-1837) переводит уровень тени глобуса 0..31 (CreateShadow::getShadowValue,
// :176-200, для точки в центре вида: earth = (0, 0, 1), солнце — getSunDirection без сезонов,
// :936-982) в 0..15 таблицей worldshades; у развёртывания может быть своя (alienDeployments shade:
// база пришельцев, оборона базы, вторые фазы TFTD) — BattlescapeGenerator::run :587-590 и
// nextStage :421.
//
// Свет местности (calculateTerrainLighting, TileEngine.cpp:116-158): каждая часть пола и объекта с
// MCD.Light_Source (getLightSource: 1 -> 15, иначе n - 1, MapData.cpp:374-382) светит кругом
// addLight (:196-221): клетке на расстоянии d — power − Round(sqrt(d²)), на всех этажах, без
// учёта стен; свет клетки — наибольший (Tile::addLight). Огня и сигнальных ракет пока нет.
// Крыши (calculateSunShading, :88-111: пол, глухой или держащий обзор — blockage DT_NONE :1959-1968,
// или объект, держащий обзор, без большой стены, кроме BLOCK, — DIR_DOWN :1948-1955) видимости не нужны:
// −2 под крышей солнце даёт только днём. Для затенения (Ф2) это ровно VM_F / VM_O маски обзора vision.c.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "pages.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "game.h"
#include "globe.h"
#include "pathfind.h"
#include "loader.h"
#include "mapgen.h"
#include "blight.h"

// Переменные с начальным значением — в коде банка (blight_s.s): страница пишется загрузчиком SPG
extern int8_t lt_world;                  // тень места миссии с глобуса (0 — отладочный бой: день)
extern uint8_t lt_pers;                  // личный свет бойцов: 1 (TileEngine.cpp:56)
extern uint8_t lt_pg;                    // страница карты света, PG_NONE — нет

// Память банка (build.ps1 ram = #B800)
#define LT_MAXS 128
static uint8_t __at(0xB800) src_x[LT_MAXS];   // источники света местности до сброса в карту
static uint8_t __at(0xB880) src_y[LT_MAXS];
static uint8_t __at(0xB900) src_p[LT_MAXS];
static uint8_t __at(0xBA00) pr[256];          // сила света части (lt_build): прямой адрес быстрее стека
static uint8_t __at(0xBB00) row[80 * 4];      // ряд поля — до 80 клеток (до #BC3F)
// сохранение боя (bsave.c reg[]) копирует эту память по адресу — двигать только вместе с ним (lt_g)
int8_t __at(0xBF00) lt_g;                // тень миссии — сценарии: 0D:3F00
static uint8_t __at(0xBF01) lt_sx;
static uint8_t __at(0xBF02) lt_sy;
static uint8_t __at(0xBF03) lt_n;        // источников в src_*
uint16_t __at(0xBF04) lt_nsrc;           // источников всего — 0D:3F04
uint16_t __at(0xBF06) lt_lit;            // клеток со светом местности ≥ 6 — 0D:3F06

// Round(sqrt(x² + y²)) для 0..15 (addLight)
static const uint8_t rdist[16][16] = {
	{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
	{ 1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
	{ 2, 2, 3, 4, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
	{ 3, 3, 4, 4, 5, 6, 7, 8, 9, 9, 10, 11, 12, 13, 14, 15 },
	{ 4, 4, 4, 5, 6, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 },
	{ 5, 5, 5, 6, 6, 7, 8, 9, 9, 10, 11, 12, 13, 14, 15, 16 },
	{ 6, 6, 6, 7, 7, 8, 8, 9, 10, 11, 12, 13, 13, 14, 15, 16 },
	{ 7, 7, 7, 8, 8, 9, 9, 10, 11, 11, 12, 13, 14, 15, 16, 17 },
	{ 8, 8, 8, 9, 9, 9, 10, 11, 11, 12, 13, 14, 14, 15, 16, 17 },
	{ 9, 9, 9, 9, 10, 10, 11, 11, 12, 13, 13, 14, 15, 16, 17, 17 },
	{ 10, 10, 10, 10, 11, 11, 12, 12, 13, 13, 14, 15, 16, 16, 17, 18 },
	{ 11, 11, 11, 11, 12, 12, 13, 13, 14, 14, 15, 16, 16, 17, 18, 19 },
	{ 12, 12, 12, 12, 13, 13, 13, 14, 14, 15, 16, 16, 17, 18, 18, 19 },
	{ 13, 13, 13, 13, 14, 14, 14, 15, 15, 16, 16, 17, 18, 18, 19, 20 },
	{ 14, 14, 14, 14, 15, 15, 15, 16, 16, 17, 17, 18, 18, 19, 20, 21 },
	{ 15, 15, 15, 15, 16, 16, 16, 17, 17, 17, 18, 19, 19, 20, 21, 21 },
};

// Globe::getPolygonTextureAndShade: уровень глобуса 0..31 -> тень боя 0..15
static const uint8_t worldshades[32] = {
	0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
	7, 7, 8, 8, 9, 9, 10, 11, 11, 12, 12, 13, 13, 14, 15, 15,
};

// GlobeStaticData::shade_gradient[t + 120] (Globe.cpp:114-160) с Clamp(0, 31) getShadowValue
static uint8_t gradient(int16_t j)
{
	if (j < -9) j = j < -66 ? -16 : j < -48 ? -15 : j < -33 ? -14 : j < -22 ? -13 : j < -15 ? -12 : j < -11 ? -11 : -10;
	else if (j > 8) j = j > 120 ? 19 : j > 98 ? 18 : j > 86 ? 17 : j > 74 ? 16 : j > 54 ? 15 : j > 38 ? 14
		: j > 26 ? 13 : j > 18 ? 12 : j > 13 ? 11 : j > 10 ? 10 : 9;
	j += 16;
	return j > 31 ? 31 : (uint8_t)j;
}

// Точка в центре вида (0, 0, 1), солнце s = getSunDirection: |e − s|² = 2 − 2·s.z, где
// s.z = sin(rot + lon)·cos(lat) = cos(lon − λs)·cos(lat), λs = 90° − rot (globe_sunlon);
// temp.x = (|e − s|² − 2)·125 = −250·s.z
uint8_t lt_world_at(uint16_t lon, int16_t lat) __banked
{
	int16_t c = (int16_t)(((int32_t)icos((uint16_t)lat) * icos(lon - globe_sunlon())) >> 14);   // s.z, Q14
	int32_t t = -250L * c;               // temp.x · 16384
	uint8_t v;
	if (t < -110L * 16384) v = 0;        // −31 -> Clamp 0
	else if (t > 120L * 16384) v = 31;   // 50 -> 31
	else v = gradient((int16_t)(t < 0 ? -((-t) >> 14) : t >> 14));   // (Sint16) — к нулю
	lt_world = (int8_t)worldshades[v];
	return (uint8_t)lt_world;
}

void lt_free(void) __banked
{
	uint8_t p = lt_pg;
	if (p != PG_NONE) pg_free(p, 1);
	lt_pg = PG_NONE;
}

void lt_info(lt_info_t *o) __banked
{
	o->g = lt_g; o->pg = lt_pg; o->pers = lt_pers;
}

uint8_t lt_toggle(void) __banked
{
	lt_pers = !lt_pers;
	return lt_pers;
}

// Источники src_* — в карту света (addLight): страница карты — в Win3
static void flush(void)
{
	uint8_t old = pg_map3(lt_pg), sx = lt_sx, sy = lt_sy, n = lt_n;
	uint8_t *const ls = (uint8_t *)0xC000;
	for (uint8_t k = 0; k < n; k++) {
		uint8_t x0 = src_x[k], y0 = src_y[k];
		int8_t p = (int8_t)src_p[k];
		for (int8_t dy = -p; dy <= p; dy++) {
			int16_t y = (int16_t)y0 + dy;
			if (y < 0 || y >= sy) continue;
			uint8_t *rp = ls + (uint16_t)y * sx;
			const uint8_t *rd = rdist[dy < 0 ? -dy : dy];
			for (int8_t dx = -p; dx <= p; dx++) {
				int16_t x = (int16_t)x0 + dx;
				if (x < 0 || x >= sx) continue;
				int8_t v = p - (int8_t)rd[dx < 0 ? -dx : dx];
				if (v > (int8_t)rp[x]) rp[x] = (uint8_t)v;
			}
		}
	}
	lt_n = 0;
	pg_map3(old);
}

static void add_src(uint8_t x, uint8_t y, uint8_t p)
{
	uint8_t n = lt_n;
	src_x[n] = x; src_y[n] = y; src_p[n] = p;
	lt_n = ++n;
	lt_nsrc++;
	if (n == LT_MAXS) flush();
}

void lt_build(uint8_t page, uint16_t dep, uint8_t stage) __banked
{
	int8_t g = lt_world;
	if (dep != 0xFFFF) {
		rtab_t t;
		if (rtab_open(RES_RULE_ALIENDEPLOYMENTS, &t) && dep < t.n) {
			int8_t s = (int8_t)rtab_word(&t, dep, offsetof(r_alienDeployments_t, shade));
			if (stage || s != -1) g = s;
		}
	}
	lt_g = g;
	lt_free();
	lt_n = 0; lt_nsrc = 0; lt_lit = 0;
	uint8_t sx = (uint8_t)mapgen_sx(), sy = (uint8_t)mapgen_sy(), sz = mapgen_sz();
	lt_sx = sx; lt_sy = sy;
	uint8_t pg = pg_alloc(1, 1);
	lt_pg = pg;
	if (pg == PG_NONE) return;           // нет страницы — местность не светит
	far_fill(FAR(pg, LT_LS), 0, (uint16_t)sx * sy);
	// Сила света частей (getLightSource) — из свойств TV_PROPS (байт 9) кусками по 21 записи
	uint8_t buf[21 * TV_PSIZE], any = 0;
	for (uint16_t p = 0; p < 256; p += 21) {
		uint8_t k = p + 21 > 256 ? (uint8_t)(256 - p) : 21;
		far_read(FAR(page + 2, TV_PROPS) + p * TV_PSIZE, buf, (uint16_t)k * TV_PSIZE);
		for (uint8_t j = 0; j < k; j++) {
			uint8_t l = buf[j * TV_PSIZE + 9];   // MCD.Light_Source
			l = l == 1 ? 15 : l > 16 ? 15 : l ? l - 1 : 0;
			pr[p + j] = l;
			any |= l;
		}
	}
	pr[0] = 0;                           // часть 0 — пусто
	if (!any) return;                    // светящих частей в миссии нет — клетки не перебирать
	far_t c = mapgen_cells();
	uint16_t rb = (uint16_t)sx * 4;
	for (uint8_t z = 0; z < sz; z++)
		for (uint8_t y = 0; y < sy; y++, c += rb) {
			far_read(c, row, rb);
			const uint8_t *q = row;
			for (uint8_t x = 0; x < sx; x++, q += 4) {
				if (pr[q[0]] | pr[q[3]]) {   // светящих мало — проверка одним «или»
					uint8_t f = pr[q[0]], o = pr[q[3]];
					if (f) add_src(x, y, f);
					if (o) add_src(x, y, o);
				}
			}
		}
	if (lt_n) flush();
	{                                    // клеток, где свет местности не даёт тьмы (сценарии)
		uint16_t n = (uint16_t)sx * sy, k = 0;
		uint8_t old = pg_map3(pg);
		const uint8_t *ls = (const uint8_t *)0xC000;
		for (uint16_t i = 0; i < n; i++) if (ls[i] >= 6) k++;
		pg_map3(old);
		lt_lit = k;
	}
}
