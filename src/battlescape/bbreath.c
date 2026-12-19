// Пузыри дыхания под водой (банк 39): BattleUnit::breathe (BattleUnit.cpp:2971-3000), Map::drawUnit
// (Map.cpp:470-478), Map::animate (:1338-1344). Юнит с бронёй drawBubbles в бою на глубине (getDepth > 0) и
// без пола над головой на каждом такте анимации (100 мс), если не дышит или идёт, начинает выдох с
// вероятностью (105 − мораль) % (идущий — нет); выдох — кадры 1..16 BREATH-1.PCK, на 17-м кончается. Кадр —
// над клеткой юнита со смещением −30 + (22 − рост).
// Рисовать пузыри кусками карты нельзя: у отряда под водой дышит полдюжины, и перерисовка раз в 100 мс съела
// бы всё время такта. Пузыри — аппаратные спрайты TSU, как стрелка над бойцом (bspr.c): в кадре цвета
// двух групп палитры — белый 48 (группа 3) и бирюзовые 240..246 (группа 15), на юнита два спрайта 8x40
// (точки кадра — в столбцах 8..14). Нулевой цвет группы у спрайта прозрачный: 48 -> 49, 240 -> 241 (почти
// те же). Спрайты поверх карты: стены пузыри не закрывают (у оригинала закрывают) — мелочь против цены.
// Плитки — лист TSU_PAGE, строки 24..63, столбцы 32..47 (группа 3) и 48..63 (группа 15) по кадрам;
// дескрипторы 32..63 S-file (16 юнитов), курсор — 64 (input.s CUR_SPR). ГСЧ — свой (RNG::seedless у
// оригинала): игровой не трогается, сценарии с poke _bat_still 1 — без пузырей.
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "tsconf.h"
#include "memmap.h"
#include "pages.h"
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "units.h"
#include "mapgen.h"
#include "sfx.h"
#include "bview.h"
#include "bbreath.h"

extern uint8_t cur_lock;                 // input.s: 1 — прерывание не трогает S-file
extern uint8_t split_on;                 // вид карты на экране (bview.c)
extern int16_t cam_x, cam_y;             // камера вида (bview.c)
extern uint8_t nunits, bat_still, wk_u;  // scr_battle.c, bview.c, bwalk.c (Win1)
extern volatile uint16_t frames;

#define BR_MAG   0xA5                    // признак «готово» (память банка при входе в бой не обнулена)
#define BR_SLOTS 16
#define BR_SPR   32                      // первый дескриптор S-file
#define BR_ROW   24                      // строка листа TSU с плитками
#define BR_COLA  32                      // столбец плиток группы 3 (кадр f — BR_COLA + f)
#define BR_COLB  48                      //   и группы 15

static uint8_t __at(0xBE00) br_f[MAX_BUNITS];      // кадр выдоха 1..16, 0 — не дышит
static uint16_t __at(0xBE28) br_arm[MAX_BUNITS];   // броня, по которой взят br_ok
static uint8_t __at(0xBE78) br_ok[MAX_BUNITS];     // BR_MAG — броня с пузырями, 1 — без
static uint8_t __at(0xBEA0) br_tiles;              // BR_MAG — плитки в листе
static uint16_t __at(0xBEA2) br_rng;
static uint8_t __at(0xBEA4) br_n;                  // слотов показано
static uint8_t __at(0xBEA5) br_tm;                 // кадр (frames) прошлого такта
static int16_t __at(0xBEB0) br_wx[BR_SLOTS];       // мировые лево и верх спрайта слота
static int16_t __at(0xBED0) br_wy[BR_SLOTS];
static uint8_t __at(0xBEF0) br_fr[BR_SLOTS];       // кадр слота 0..15

void br_reset(void) __banked
{
	br_tiles = 0;
	br_n = 0;
	br_rng = 0x5A17;                         // своё начало (память банка не обнулена — иначе ряд зависит от мусора)
	memset(br_f, 0, sizeof br_f);
	memset(br_ok, 0, sizeof br_ok);
}

static void sfile(uint8_t idx, uint16_t w0, uint16_t w1, uint16_t w2)
{
	volatile uint16_t *sf = (volatile uint16_t *)0xC200;
	sf[idx * 3] = w0; sf[idx * 3 + 1] = w1; sf[idx * 3 + 2] = w2;
}

void br_show(void) __banked
{
	uint8_t old = pg_win3(), n = split_on && br_tiles == BR_MAG ? br_n : 0;   // до br_reset — мусор
	cur_lock = 1;
	pg_map3(SCRATCH_PAGE);
	TS_FMADDR = FMADDR_EN | 0x0C;
	for (uint8_t s = 0; s < BR_SLOTS; s++) {
		uint16_t w0 = 0, w1 = 0;
		if (s < n) {
			int16_t x = br_wx[s] + cam_x, y = br_wy[s] + cam_y;
			if (x >= 0 && x <= 320 - 8 && y >= 0 && y <= 144 - 40) {
				w0 = (uint16_t)y | 0x0800 | 0x2000;   // высота 40 (YS = 4), виден
				w1 = (uint16_t)x;                     // ширина 8 (XS = 0)
			}
		}
		uint8_t f = br_fr[s];
		sfile((uint8_t)(BR_SPR + s * 2), w0, w1, (uint16_t)(0x3000 | ((BR_ROW / 8) << 6) | (BR_COLA + f)));
		sfile((uint8_t)(BR_SPR + s * 2 + 1), w0, w1, (uint16_t)(0xF000 | ((BR_ROW / 8) << 6) | (BR_COLB + f)));
	}
	TS_FMADDR = 0;
	pg_map3(old);
	cur_lock = 0;
}

// Кадры BREATH-1.PCK (набор SPRSET: обрезанные кадры 32x40) — в плитки листа TSU по группам цветов
static uint8_t tiles_build(void)
{
	res_t r;
	if (!res_find(RES_BREATH_1_PCK, &r)) return 0;
	uint16_t nfr = far_word(r.phys);
	far_t fd = r.phys + 4 + (uint32_t)nfr * 6;
	uint8_t old = pg_win3();
	pg_map3(TSU_PAGE);
	for (uint8_t y = BR_ROW; y < BR_ROW + 40; y++) memset((uint8_t *)0xC000 + (uint16_t)y * 256 + BR_COLA * 4, 0, 128);
	for (uint8_t f = 0; f < 16 && f < nfr; f++) {
		uint8_t e6[6];
		far_read(r.phys + 4 + (uint32_t)f * 6, e6, 6);
		far_t src = fd + ((uint32_t)(e6[4] | (e6[5] << 8)) << 1);
		uint8_t w = e6[2] > 32 ? 32 : e6[2];
		for (uint8_t yy = 0; yy < e6[3]; yy++) {
			uint8_t row[32], py = (uint8_t)(e6[1] + yy);
			far_read(src + (uint16_t)yy * e6[2], row, w);
			pg_map3(TSU_PAGE);               // дальнее чтение могло сменить Win3
			if (py >= 40) continue;
			for (uint8_t x = 0; x < w; x++) {
				uint8_t c = row[x], px = (uint8_t)(e6[0] + x - 8);
				if (!c || px > 7) continue;
				uint8_t g = c >> 4, i = c & 15, col;
				if (g == 3) col = BR_COLA + f;
				else if (g == 15) col = BR_COLB + f;
				else continue;
				if (!i) i = 1;                   // нулевой цвет группы у спрайта прозрачный
				uint8_t *p = (uint8_t *)0xC000 + (uint16_t)(BR_ROW + py) * 256 + col * 4 + (px >> 1);
				if (px & 1) *p = (uint8_t)((*p & 0xF0) | i);
				else *p = (uint8_t)((*p & 0x0F) | (i << 4));
			}
		}
	}
	pg_map3(old);
	return 1;
}

static uint8_t rnd100(void)
{
	br_rng = (uint16_t)(br_rng * 25173u + 13849u);
	return (uint8_t)(((uint16_t)(br_rng >> 8) * 100) >> 8);
}

// Броня с пузырями (Armor::drawBubbles) — кэш по номеру брони
static uint8_t bubbles(uint8_t i, uint16_t armor)
{
	uint16_t a = br_arm[i];
	uint8_t k = br_ok[i];
	if (a == armor && (k == BR_MAG || k == 1)) return k == BR_MAG;
	rtab_t t;
	k = 1;
	if (armor != 0xFFFF && rtab_open(RES_RULE_ARMORS, &t) && armor < t.n &&
	    (rtab_word(&t, armor, offsetof(r_armors_t, flags)) & ARMORS_F_DRAW_BUBBLES)) k = BR_MAG;
	br_arm[i] = armor;
	br_ok[i] = k;
	return k == BR_MAG;
}

void br_tick(void) __banked
{
	uint8_t f = (uint8_t)frames, t0 = br_tm;
	if ((uint8_t)(f - t0) < 5) return;       // такт анимации боя — 100 мс
	br_tm = f;
	uint8_t had = br_n, still = bat_still;
	if (!bat_depth() || still || res_game() != 2) {
		if (had) { br_n = 0; br_show(); }
		return;
	}
	if (br_tiles != BR_MAG) {
		if (!tiles_build()) return;
		br_tiles = BR_MAG;
	}
	uint8_t n = nunits, lvl = bv_level(), wu = wk_u, k = 0;
	if (n > MAX_BUNITS) n = MAX_BUNITS;
	uint16_t sx = mapgen_sx(), sy = mapgen_sy();
	uint8_t sz = mapgen_sz();
	far_t cells = mapgen_cells();
	for (uint8_t i = 0; i < n; i++) {
		unit_t u;
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		if (!u.alive || !bubbles(i, u.armor_rule)) { br_f[i] = 0; continue; }
		// пол над головой — не дышит (Map::animate: getFloorAbove), кадр прежний
		if (u.z + 1 < sz) {
			uint8_t fl = far_byte(cells + ((uint32_t)((uint16_t)(u.z + 1) * sy + u.y) * sx + u.x) * 4);
			if (fl) continue;
		}
		uint8_t fr = br_f[i], go = fr != 0, walking = i == wu;
		if (!go || walking) {
			go = !walking && rnd100() < (uint8_t)(105 - (u.mor > 105 ? 105 : u.mor));
			fr = 0;
		}
		if (go) { fr++; if (fr >= 17) fr = 0; }
		br_f[i] = fr;
		if (!fr || k >= BR_SLOTS || u.z > lvl || !(u.faction == FACTION_PLAYER || u.seen)) continue;
		uint8_t h = u.kneel ? u.h_kneel : u.h_stand;
		br_wx[k] = ((int16_t)u.x - (int16_t)u.y) * 16 + 8;
		br_wy[k] = ((int16_t)u.x + (int16_t)u.y) * 8 - (int16_t)u.z * 24 - 30 + (22 - (int16_t)h);
		br_fr[k] = (uint8_t)(fr - 1);
		k++;
	}
	br_n = k;
	if (k || had) br_show();
}
