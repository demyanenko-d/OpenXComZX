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
#include "memmap.h"
#include "tsconf.h"
#include "vision.h"
#include "bview.h"
#include "bbreath.h"
#include "blight.h"

// Переменные с начальным значением — в коде банка (blight_s.s): страница пишется загрузчиком SPG
extern int8_t lt_world;                  // тень места миссии с глобуса (0 — отладочный бой: день)
extern uint8_t lt_pers;                  // личный свет бойцов: 1 (TileEngine.cpp:56)
extern uint8_t lt_pg;                    // страница карты света, PG_NONE — нет
extern volatile uint16_t frames;         // crt0.s
extern int16_t cam_x, cam_y;             // камера вида (bview.c, Win1)

// Память банка (build.ps1 ram = #A000). #A000–#AFFF — таблицы тени (sh_tabs): тень s — с #9F00 + s·256;
// #B000–#B5FF — очередь кадров на затенение (sh_get кладёт, sh_fill разбирает; 384 записи): адрес
// записи хэш-таблицы, DMALEN, строк — по 4 байта; #B600 — строки круга света (lt_lrow)
#define SH_TAB 0x9F00
#define SH_Q   ((uint8_t *)0xB000)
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
// Затенение (Ф2): поле, страница тумана (тень — его старшая тетрада), свет бойцов прошлого пересчёта
static uint8_t __at(0xBF08) lt_sz;
static uint8_t __at(0xBF09) lt_fog;      // первая страница тумана (vision.c), PG_NONE — нет
static uint8_t __at(0xBF0A) em_n;        // бойцов со светом; #FF — тень ещё не считана (вся карта)
static int8_t __at(0xBF0B) lt_r;         // дальше этого (max |dx|, |dy|) свет бойца тени не меняет
static uint8_t __at(0xBF0C) lt_c2;       // 2 — тень миссии ≤ 4: под крышей солнце слабее на 2
static uint8_t __at(0xBC40) em_x[MAX_BUNITS];
static uint8_t __at(0xBC68) em_y[MAX_BUNITS];   // до #BC8F
static uint8_t __at(0xBC90) rl_l[80];    // relight: свет ряда (местность, затем и бойцы)
static uint8_t __at(0xBD00) rl_f[80];    //   крыша ряда (этаж самой высокой, 0 — нет)
static uint8_t __at(0xBD50) rl_s[80];    //   тень ·16 этажа (lt_map), до #BD9F
static uint8_t __at(0xBE00) lt_so[32];   // тень ·16 по свету 0..15: на открытом, с #BE10 — под крышей
static uint8_t __at(0xBF35) lt_z;        // lt_map: этаж (#FF — без крыш)
// blight_s.s: тени ·16 ряда по свету src и крышам rl_f (под крышей, если rl_f > lt_z), lt_nn штук
void lt_map(uint8_t *dst, const uint8_t *src);
// Строки круга личного света: [dy][dx + 15] = max(0, 15 − Round(sqrt(dx² + dy²))), dy 0..14 (до #B7D1)
static uint8_t __at(0xB600) lt_lrow[15 * 31];
// Отложенная перерисовка середины шага бойца (bw_repaint ниже)
// Признаки включены только значением DQ_ON: память банка не обнуляется, и при входе в бой в ней мусор
// (так перерисовки тумана и света копились до первого шага — bat_night)
#define DQ_ON 0xA5
static uint8_t __at(0xBF40) dq_arm;      // DQ_ON — идёт такт шага бойца (bv_walk_tick_m)
static uint8_t __at(0xBF41) dq_mode;     // DQ_ON — копить до bw_flush
static uint8_t __at(0xBF42) dq_on;       // есть отложенное
static int16_t __at(0xBF43) dq_lo;
static int16_t __at(0xBF45) dq_hi;
static int16_t __at(0xBF47) dq_top;
static int16_t __at(0xBF49) dq_bot;
static uint8_t __at(0xBF30) lt_nn;       // lt_add, lt_put: клеток
static uint8_t __at(0xBF31) lt_j0;       // lt_put: номер первой в ряду
static uint8_t __at(0xBF32) lt_jmin;     //   первая и последняя сменившиеся
static uint8_t __at(0xBF33) lt_jmax;
// blight_s.s: max-слияние строки света (dst[i] = max(dst[i], src[i]), lt_nn штук) и запись теней ряда
// в туман (старшая тетрада; сменившихся — ответ, крайние — lt_jmin / lt_jmax)
void lt_add(uint8_t *dst, const uint8_t *src);
uint8_t lt_put(uint8_t *fog, const uint8_t *s);
// Кэш затенённых кадров (sh_get — blight_s.s, те же адреса)
static uint16_t __at(0xBF10) sh_qn;      // кадров в очереди на затенение
static uint16_t __at(0xBF12) sh_cnt;     // записей в хэш-таблице — 0D:3F12
static uint8_t __at(0xBF14) sh_pg;       // страница, куда кладётся следующий кадр
static uint16_t __at(0xBF15) sh_off;     //   и место в ней
static uint8_t __at(0xBF17) sh_ovf;      // места не хватило: список вида собрать заново
static uint16_t __at(0xBF18) sh_over;    // переполнений — 0D:3F18
static uint16_t __at(0xBF1A) sh_miss;    // промахов (кадров затенено) — 0D:3F1A
static uint8_t __at(0xBF1D) sh_th;       // старший байт таблицы тени для sh_run
static uint16_t __at(0xBF20) lt_cells;   // клеток со сменившейся тенью — 0D:3F20
static uint16_t __at(0xBF22) lt_frames;  // кадров на пересчёт — 0D:3F22
static int16_t __at(0xBF24) bb_d0;       // прямоугольник сменившегося: x - y, x + y, этаж
static int16_t __at(0xBF26) bb_d1;
static int16_t __at(0xBF28) bb_s0;
static int16_t __at(0xBF2A) bb_s1;
static uint8_t __at(0xBF2C) bb_z0;
static uint8_t __at(0xBF2D) bb_z1;
static uint8_t __at(0xBF2E) bb_on;
void sh_run(uint8_t *p, uint16_t n);     // blight_s.s: n байт p через таблицу sh_th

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

// Таблицы тени (StandardShade, Surface.cpp:942-952): прозрачный 0 остаётся 0, иначе уровень в рампе
// (младшая тетрада) + s; дальше 15 — ровно цвет 15, «так темно, что перешло бы в другой цвет». Тень 16 —
// силуэт неразведанного (Map.cpp:661), пока не нужен
static void sh_tabs(void)
{
	for (uint8_t s = 1; s <= 16; s++) {
		uint8_t *t = (uint8_t *)(SH_TAB + (uint16_t)s * 256);
		uint8_t b = 0;
		do {
			uint8_t lo = (uint8_t)((b & 15) + s);
			*t++ = !b ? 0 : lo > 15 ? 15 : (uint8_t)((b & 0xF0) | lo);
		} while (++b);
	}
	uint8_t *p = lt_lrow;                // круг addLight: power − Round(d), power 15
	for (uint8_t dy = 0; dy < 15; dy++)
		for (int8_t dx = -15; dx <= 15; dx++) {
			int8_t v = (int8_t)(15 - rdist[dy][dx < 0 ? -dx : dx]);
			*p++ = v > 0 ? (uint8_t)v : 0;
		}
}

void sh_reset(void) __banked
{
	far_fill(FAR(SHADE_PAGE, 0), 0, 0x4000);
	sh_qn = 0; sh_cnt = 0; sh_pg = SHADE_PAGE + 1; sh_off = 0; sh_ovf = 0;
}

// Кадры очереди: копия источника DMA в кэш и затенение таблицей. 1 — было переполнение: кэш сброшен,
// список вида собрать заново (его кадры, не попавшие в кэш, нарисованы бы без тени)
uint8_t sh_fill(void) __banked
{
	uint16_t n = sh_qn;
	if (n) {
		uint8_t old = pg_win3();
		const uint8_t *q = SH_Q;
		for (; n; n--, q += 4) {
			uint8_t s[7];
			pg_map3(SHADE_PAGE);
			memcpy(s, (const uint8_t *)(q[0] | (q[1] << 8)), 7);
			uint8_t len = q[2], rows = q[3];
			while (TS_DMASTATUS & DMASTATUS_ACT)
				;
			TS_DMASAL = s[1]; TS_DMASAH = s[2]; TS_DMASAX = s[0];
			TS_DMADAL = s[5]; TS_DMADAH = s[6]; TS_DMADAX = s[4];
			TS_DMALEN = len; TS_DMANUM = (uint8_t)(rows - 1);
			TS_DMACTRL = DMA_RAM_RAM;
			while (TS_DMASTATUS & DMASTATUS_ACT)
				;
			pg_map3(s[4]);
			sh_th = (uint8_t)((SH_TAB >> 8) + s[3]);
			sh_run((uint8_t *)(0xC000 + (s[5] | (s[6] << 8))), (uint16_t)(len + 1) * 2 * rows);
		}
		pg_map3(old);
		sh_qn = 0;
	}
	if (!sh_ovf) return 0;
	sh_reset();
	sh_over++;
	return 1;
}

// Крыши (calculateSunShading, TileEngine.cpp:94-109): клетка под крышей, если на этаже выше есть пол,
// глухой или держащий обзор (blockage O_FLOOR, :1959-1968), или объект, держащий обзор, без большой
// стены, кроме BLOCK (DIR_DOWN, :1948-1955) — ровно VM_F и VM_O маски обзора vision.c. В карту
// (LT_LS + sx·sy) — этаж самой высокой такой клетки над (x, y): под крышей все этажи ниже
static void roofs(uint8_t sx, uint8_t sy, uint8_t sz)
{
	uint8_t mp = vis_mask_page();
	if (mp == PG_NONE) return;
	uint16_t n = (uint16_t)sx * sy;
	far_t m = FAR(mp, 0) + n;            // этаж 1
	for (uint8_t z = 1; z < sz; z++)
		for (uint8_t y = 0; y < sy; y++, m += sx) {
			far_read(m, row, sx);
			uint8_t old = pg_map3(lt_pg);
			uint8_t *rf = (uint8_t *)0xC000 + n + (uint16_t)y * sx;
			for (uint8_t x = 0; x < sx; x++) {
				uint8_t b = row[x];
				if ((b & VMASK_F) || ((b & VMASK_O) && (b >> 4) <= 1)) rf[x] = z;
			}
			pg_map3(old);
		}
}

static void ls_build(uint8_t page, uint8_t sx, uint8_t sy, uint8_t sz);

void lt_build(uint8_t page, uint16_t dep, uint8_t stage) __banked
{
	dq_arm = dq_mode = dq_on = 0;           // отложенная перерисовка шага (ниже) — выключена
	br_reset();                              // пузыри дыхания (bbreath.c): никто не дышит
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
	lt_sx = sx; lt_sy = sy; lt_sz = sz;
	lt_fog = vis_fog_page();             // тень клеток — в тумане (vis_build уже был)
	em_n = 0xFF;                         // тень всей карты посчитает первый lt_units (обзор при высадке)
	sh_tabs();
	sh_reset();
	sh_over = 0; sh_miss = 0;
	uint8_t pg = pg_alloc(1, 1);
	lt_pg = pg;
	if (pg == PG_NONE) return;           // нет страницы — местность не светит
	far_fill(FAR(pg, LT_LS), 0, (uint16_t)sx * sy * 2);   // свет местности и крыши
	if (g <= 4) roofs(sx, sy, sz);       // ночью крыша солнцу не мешает (TileEngine.cpp:95)
	ls_build(page, sx, sy, sz);
}

// Свет местности (calculateTerrainLighting)
static void ls_build(uint8_t page, uint8_t sx, uint8_t sy, uint8_t sz)
{
	uint8_t pg = lt_pg;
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

// ---------------------------------------------------------------- тень клеток для отрисовки (Ф2)

// Клетка сменила тень: прямоугольник перерисовки (в осях вида, как vision.c fog_bb). Вдоль ряда x - y и
// x + y растут вместе с x — хватает крайних сменившихся клеток ряда
static void mark(uint8_t x, uint8_t y, uint8_t z)
{
	int16_t d = (int16_t)x - y, s = (int16_t)x + y;
	if (!bb_on) { bb_d0 = bb_d1 = d; bb_s0 = bb_s1 = s; bb_z0 = bb_z1 = z; bb_on = 1; return; }
	if (d < bb_d0) bb_d0 = d;
	if (d > bb_d1) bb_d1 = d;
	if (s < bb_s0) bb_s0 = s;
	if (s > bb_s1) bb_s1 = s;
	uint8_t z0 = bb_z0, z1 = bb_z1;      // сравнения байтов — с копиями (SDCC 4.5)
	if (z < z0) bb_z0 = z;
	if (z > z1) bb_z1 = z;
}

// Тень клеток [x0, x1] x [y0, y1] на всех этажах (Tile::getShade = max(0, 15 − max(свет слоёв)),
// Tile.cpp:445-456): солнце 15 − g, под крышей при g ≤ 4 — на 2 меньше (calculateSunShading :88-111),
// местность (LT_LS), бойцы — круг 15 − Round(d) от каждого (calculateUnitLighting :163-188, addLight
// :196-221: один свет на все этажи). Сменившаяся — в старшую тетраду байта тумана и в прямоугольник
// Тени ряда (клетка номер i тумана, w штук) — в туман (lt_put, blight_s.s, кусками в пределах
// страницы); крайние сменившиеся — в rw_j0 / rw_j1
static uint8_t __at(0xBF36) rw_j0;
static uint8_t __at(0xBF37) rw_j1;
static uint8_t put_row(uint16_t i, uint8_t w, const uint8_t *s)
{
	uint8_t j = 0, any = 0;
	while (j < w) {
		uint16_t o = i & 0x3FFF, rem = 0x4000 - o;
		uint8_t k = (uint16_t)(w - j) < rem ? (uint8_t)(w - j) : (uint8_t)rem;
		pg_map3((uint8_t)(lt_fog + (uint8_t)(i >> 14)));
		lt_j0 = j; lt_nn = k;
		uint8_t c = lt_put((uint8_t *)0xC000 + o, s + j);
		if (c) {
			lt_cells += c;
			uint8_t a = lt_jmin, b = lt_jmax;
			if (!any || a < rw_j0) rw_j0 = a;
			if (!any || b > rw_j1) rw_j1 = b;
			any = 1;
		}
		j += k; i += k;
	}
	return any;
}

static void relight(uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1)
{
	uint8_t sz = lt_sz, lp = lt_pg, ne = em_n, c2 = lt_c2, sx = lt_sx;
	int8_t r = lt_r, sun = (int8_t)(15 - lt_g);
	uint8_t w = (uint8_t)(x1 - x0 + 1);
	uint16_t n = (uint16_t)sx * lt_sy;
	uint8_t old = pg_win3();
	const uint8_t *const ram = (const uint8_t *)0xC000;
	for (uint8_t l = 0; l < 16; l++) {   // тень ·16 по свету 0..15: на открытом и под крышей
		int8_t m = (int8_t)l > sun ? (int8_t)l : sun, mr = (int8_t)l > sun - c2 ? (int8_t)l : (int8_t)(sun - c2);
		lt_so[l] = m >= 15 ? 0 : (uint8_t)((15 - m) << 4);
		lt_so[16 + l] = mr >= 15 ? 0 : (uint8_t)((15 - mr) << 4);
	}
	uint8_t ur = (uint8_t)r;             // r ≥ 0 (lt_units)
	uint16_t ro = (uint16_t)y0 * sx + x0;
	for (uint8_t y = y0; ; y++, ro += sx) {
		pg_map3(lp);
		memcpy(rl_l, ram + ro, w);           // свет местности
		if (c2) memcpy(rl_f, ram + n + ro, w);   // крыши
		for (uint8_t k = 0; k < ne; k++) {   // свет бойцов (lt_lrow — строка круга на расстоянии dy)
			uint8_t ey = em_y[k], ex = em_x[k];
			uint8_t dy = y > ey ? (uint8_t)(y - ey) : (uint8_t)(ey - y);
			if (dy > ur) continue;
			uint8_t a = ex > (uint8_t)(x0 + ur) ? (uint8_t)(ex - ur) : x0;
			uint8_t b = (uint8_t)(ex + ur) < x1 ? (uint8_t)(ex + ur) : x1;
			if (a > b) continue;
			lt_nn = (uint8_t)(b - a + 1);
			lt_add(rl_l + (uint8_t)(a - x0), lt_lrow + (uint16_t)(dy * 31) + (uint8_t)(a + 15 - ex));
		}
		lt_nn = w;
		lt_z = 0xFF;                     // без крыш: тень на всех этажах одна
		if (!c2) lt_map(rl_s, rl_l);
		uint16_t i = ro;
		uint8_t j0 = 0xFF, j1 = 0, z0 = 0xFF, z1 = 0;
		for (uint8_t z = 0; z < sz; z++, i += n) {
			if (c2) { lt_z = z; lt_nn = w; lt_map(rl_s, rl_l); }
			uint8_t a, b;
			uint16_t o = i & 0x3FFF;
			if (o + w <= 0x4000) {           // ряд в одной странице тумана — сразу
				pg_map3((uint8_t)(lt_fog + (uint8_t)(i >> 14)));
				lt_j0 = 0; lt_nn = w;
				uint8_t c = lt_put((uint8_t *)0xC000 + o, rl_s);
				if (!c) continue;
				lt_cells += c;
				a = lt_jmin; b = lt_jmax;
			} else {
				if (!put_row(i, w, rl_s)) continue;
				a = rw_j0; b = rw_j1;
			}
			if (a < j0) j0 = a;
			if (b > j1) j1 = b;
			if (z0 == 0xFF) z0 = z;
			z1 = z;
		}
		if (z0 != 0xFF) {                // ряд: крайние клетки и этажи — в прямоугольник
			mark((uint8_t)(x0 + j0), y, z0);
			mark((uint8_t)(x0 + j1), y, z1);
		}
		if (y == y1) break;
	}
	pg_map3(old);
}

// Сменилось под тенью: перерисовать. Ночью свет бойца после шага меняет тень в круге 15 клеток — больше
// экрана; нарисованное вне экрана (запас прокрутки) с той стороны забывается, его дорисуют полосы
// Отложенная перерисовка середины шага бойца (bwalk.c bv_walk_tick_m): на ней подряд шли три куска — кадр
// шага, открывшийся туман и свет бойца (scr_battle.c see_update), у каждого сборка проходит все клетки
// заново. Кусок, чьё объединение с отложенным не больше суммы их площадей, сливается с ним; bw_flush рисует

void bw_repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked
{
	if (dq_mode != DQ_ON) { bv_repaint(lo, hi, top, bot); return; }
	if (dq_on) {
		int16_t ul = lo < dq_lo ? lo : dq_lo, uh = hi > dq_hi ? hi : dq_hi;
		int16_t ut = top < dq_top ? top : dq_top, ub = bot > dq_bot ? bot : dq_bot;
		int32_t a = (int32_t)(uh - ul + 1) * (ub - ut + 1);
		if (a > (int32_t)(hi - lo + 1) * (bot - top + 1) + (int32_t)(dq_hi - dq_lo + 1) * (dq_bot - dq_top + 1))
			bv_repaint(dq_lo, dq_hi, dq_top, dq_bot);
		else { lo = ul; hi = uh; top = ut; bot = ub; }
	}
	dq_lo = lo; dq_hi = hi; dq_top = top; dq_bot = bot;
	dq_on = 1;
}

void bw_arm(uint8_t on) __banked
{
	dq_arm = on ? DQ_ON : 0;
}

uint8_t bw_mid(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked
{
	if (dq_arm != DQ_ON) return 0;
	dq_mode = DQ_ON;
	dq_on = 0;
	bw_repaint(lo, hi, top, bot);
	return 1;
}

void bw_flush(void) __banked
{
	dq_mode = 0;
	if (!dq_on) return;
	dq_on = 0;
	bv_repaint(dq_lo, dq_hi, dq_top, dq_bot);
}

static void lt_paint(int16_t lo, int16_t hi, int16_t top, int16_t bot)
{
	if (dl_ok) {
		int16_t wl = -cam_x, wr = wl + SCREEN_W - 1, wt = -cam_y, wb = wt + 143;
		if (lo < wl && vx_lo < wl) vx_lo = wl;
		if (hi > wr && vx_hi > wr) vx_hi = wr;
		if (top < wt && vy_lo < wt) vy_lo = wt;
		if (bot > wb && vy_hi > wb) vy_hi = wb;
	}
	bw_repaint(lo, hi, top, bot);           // на середине шага бойца — вместе с его кадром (bwalk.c)
}

static uint8_t em_has(const uint8_t *xs, const uint8_t *ys, uint8_t n, uint8_t x, uint8_t y)
{
	for (uint8_t k = 0; k < n; k++) if (xs[k] == x && ys[k] == y) return 1;
	return 0;
}

void lt_units(const void *vp, uint8_t n) __banked
{
	const vu_t *v = (const vu_t *)vp;
	if (lt_fog == PG_NONE || lt_pg == PG_NONE) return;
	uint16_t f0 = frames;
	uint8_t nx[MAX_BUNITS], ny[MAX_BUNITS], nn = 0;
	if (lt_pers)                         // живые FACTION_PLAYER (calculateUnitLighting :178)
		for (uint8_t i = 0; i < n && i < MAX_BUNITS; i++)
			if ((v[i].flags & VU_ALIVE) && (v[i].dir & VU_XD)) { nx[nn] = v[i].x; ny[nn++] = v[i].y; }
	int8_t g = lt_g;
	uint8_t c2 = g <= 4 ? 2 : 0;
	int8_t r = (int8_t)(g + c2 - 1);     // свет бойца 15 − d сильнее самого слабого солнца, пока d < g + c2
	if (r > 14) r = 14;
	lt_c2 = c2; lt_r = r;
	uint8_t on = em_n, sx = lt_sx, sy = lt_sy;
	int16_t x0 = 255, y0 = 255, x1 = -1, y1 = -1;
	if (on == 0xFF) { x0 = 0; y0 = 0; x1 = sx - 1; y1 = sy - 1; }
	else if (r >= 0) {                   // сдвинувшиеся (ушёл, пришёл) — их круги
		for (uint8_t k = 0; k < on + nn; k++) {
			uint8_t x, y;
			if (k < on) { x = em_x[k]; y = em_y[k]; if (em_has(nx, ny, nn, x, y)) continue; }
			else { x = nx[k - on]; y = ny[k - on]; if (em_has(em_x, em_y, on, x, y)) continue; }
			if (x < x0) x0 = x;
			if (x > x1) x1 = x;
			if (y < y0) y0 = y;
			if (y > y1) y1 = y;
		}
		x0 -= r; y0 -= r; x1 += r; y1 += r;
		if (x0 < 0) x0 = 0;
		if (y0 < 0) y0 = 0;
		if (x1 >= sx) x1 = sx - 1;
		if (y1 >= sy) y1 = sy - 1;
	}
	em_n = nn;
	memcpy(em_x, nx, nn);
	memcpy(em_y, ny, nn);
	if (x1 < x0 || y1 < y0) return;
	bb_on = 0; lt_cells = 0;
	relight((uint8_t)x0, (uint8_t)y0, (uint8_t)x1, (uint8_t)y1);
	lt_frames = frames - f0;
	if (bb_on) lt_paint(bb_d0 * 16, bb_d1 * 16 + 31, bb_s0 * 8 - (int16_t)bb_z1 * 24 - 24, bb_s1 * 8 - (int16_t)bb_z0 * 24 + 39);
}