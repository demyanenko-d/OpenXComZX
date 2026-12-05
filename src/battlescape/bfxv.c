// Спрайты эффектов поверх вида на чистом фоне (банк 42): площадной взрыв, пуля, брошенный предмет.
// Раньше каждый кадр эффекта перерисовывал свой прямоугольник через вид (bview.c bv_fx -> repaint: гашение,
// разбор клеток в дисплей-лист, прогон, перенос) — по профилю шаг взрыва стоил ~8 кадров при темпе
// оригинала 2.5 (ExplosionBState: DEFAULT_ANIM_SPEED / 2 = 50 мс). Пока эффект идёт, карта под ним не
// меняется, поэтому чистое окно камеры R (мировые; в пределах нарисованного) снимается один раз (fv_begin)
// в FXS — страницы #18–#1F основного холста (map.h BAT_FXS_PAGE; строки 256–511 в бою не заняты) кольцом
// 512x256 с раскладкой холстов карты: точка (x, y) — столбец (x + BIAS) & 511, строка (y + BIAS) & 255.
// Кадр (fv_show) — три пересылки DMA без единой клетки: кусок фона из FXS в скрытый холст, спрайты
// записей TV_FX туда же (BLT1 — без нулевых точек), кусок — в видимый (как частичная перерисовка вида,
// 17 §3). Спрайты не режутся: вне куска скрытый холст — черновик (bview.c), в видимый идёт только кусок.
#include <stdint.h>
#include "tsconf.h"
#include "memmap.h"
#include "far.h"
#include "loader.h"
#include "bview.h"
#include "bfxv.h"

#define VIEW_H   144                     // окно карты (bview.c)
#define BIAS     1024                    // мировые X и Y — в ±1024 (bview.c)
#define CANVAS_X (CANVAS2_PAGE ^ CANVAS3_PAGE)   // видимый холст ^ CANVAS_X — скрытый
#define FXS      BAT_FXS_PAGE
#define D_RING   (DMA_RAM_RAM | DMA_S_ALGN | DMA_D_ALGN | DMA_ASZ)
#define D_SPR    (DMA_BLT1 | DMA_D_ALGN | DMA_ASZ)

extern uint8_t vis_pg;                   // bview.c: первая страница видимого холста

// Память банка 42 (build.ps1 ram = #BC00): окно, снятое в FXS
static int16_t __at(0xBD60) r_lo;
static int16_t __at(0xBD62) r_hi;
static int16_t __at(0xBD64) r_top;
static int16_t __at(0xBD66) r_bot;

static void dma_go(far_t s, far_t d, uint8_t len, uint8_t num, uint8_t ctrl)
{
	while (TS_DMASTATUS & DMASTATUS_ACT)
		;
	TS_DMASAL = (uint8_t)s; TS_DMASAH = (uint8_t)(s >> 8) & 0x3F; TS_DMASAX = FAR_PAGE(s);
	TS_DMADAL = (uint8_t)d; TS_DMADAH = (uint8_t)(d >> 8) & 0x3F; TS_DMADAX = FAR_PAGE(d);
	TS_DMALEN = len;
	TS_DMANUM = num;
	TS_DMACTRL = ctrl;
}

// Точка кольца: строка r (0..511), столбец c; у FXS строк 256 (страниц 8), у холста карты — 512
static far_t ring_at(uint8_t base, uint16_t r, uint16_t c)
{
	uint8_t pg = (uint8_t)(r >> 5);
	if (base == FXS) pg &= 7;
	return FAR(base + pg, ((r & 31) << 9) | c);
}

// Мировой прямоугольник (lo чётный, hi нечётный) из кольца sb в кольцо db: куски до стыка кольца по X и
// по 256 строк (кольцо FXS — 256 строк; у DMA за запуск не больше 256 пачек)
static void rcopy(uint8_t sb, uint8_t db, int16_t lo, int16_t hi, int16_t top, int16_t bot)
{
	uint16_t w = (uint16_t)(hi - lo + 1), c = (uint16_t)(lo + BIAS) & 511;
	while (w) {
		uint16_t cw = 512 - c;
		if (cw > w) cw = w;
		uint16_t n = (uint16_t)(bot - top + 1), r = (uint16_t)(top + BIAS) & 511;
		while (n) {
			uint16_t rh = 256 - (r & 255);
			if (rh > n) rh = n;
			dma_go(ring_at(sb, r, c), ring_at(db, r, c), (uint8_t)(cw / 2 - 1), (uint8_t)(rh - 1), D_RING);
			r = (r + rh) & 511;
			n -= rh;
		}
		w -= cw;
		c = 0;
	}
}

// Спрайт записи e (мировые x, y и кадр TE_SIZE: страница, смещение, DMALEN, высота, dx, dy, ширина) — в
// холст hp; x — к чётному (DMA адресует словами; вид такие кадры пропускает — у облаков взрыва их половина)
static void blit(uint8_t hp, const uint8_t *e)
{
	const uint8_t *te = e + 4;
	uint8_t w = te[7], h = te[4];
	if (!w) return;
	uint16_t c = (uint16_t)((int16_t)(e[0] | (e[1] << 8)) + te[5] + BIAS) & 510;
	uint16_t r = (uint16_t)((int16_t)(e[2] | (e[3] << 8)) + te[6] + BIAS) & 511;
	far_t s = ((far_t)te[0] << 14) + (uint16_t)(te[1] | (te[2] << 8));
	if (c + w <= 512) {
		while (h) {                          // пачками строк до низа кольца
			uint16_t rh = 512 - r;
			if (rh > h) rh = h;
			dma_go(s, ring_at(hp, r, c), te[3], (uint8_t)(rh - 1), D_SPR);
			s += rh * w;
			r = 0;
			h -= (uint8_t)rh;
		}
		return;
	}
	// На стыке по X — по строке: конец строки кольца и её начало. Кадр на столбце 0 кольца — частое дело
	// (столбец 0 — мировой x 0, диагональ середины карты), поэтому цикл — без 32-битных адресов и вызовов
	uint8_t w1 = (uint8_t)(512 - c), l1 = (uint8_t)(w1 / 2 - 1), l2 = (uint8_t)((w - w1) / 2 - 1);
	uint8_t sp = FAR_PAGE(s), dp = (uint8_t)(hp + (r >> 5));
	uint16_t so = FAR_OFFS(s), d0 = (r & 31) << 9;
	for (; h; h--) {
		uint16_t s2 = so + w1;
		uint8_t sp2 = sp;
		if (s2 >= 0x4000) { s2 -= 0x4000; sp2++; }
		while (TS_DMASTATUS & DMASTATUS_ACT)
			;
		TS_DMASAL = (uint8_t)so; TS_DMASAH = (uint8_t)(so >> 8); TS_DMASAX = sp;
		TS_DMADAL = (uint8_t)c; TS_DMADAH = (uint8_t)((d0 | c) >> 8); TS_DMADAX = dp;
		TS_DMALEN = l1; TS_DMANUM = 0; TS_DMACTRL = D_SPR;
		while (TS_DMASTATUS & DMASTATUS_ACT)
			;
		TS_DMASAL = (uint8_t)s2; TS_DMASAH = (uint8_t)(s2 >> 8); TS_DMASAX = sp2;
		TS_DMADAL = 0; TS_DMADAH = (uint8_t)(d0 >> 8); TS_DMADAX = dp;
		TS_DMALEN = l2; TS_DMANUM = 0; TS_DMACTRL = D_SPR;
		so += w;
		if (so >= 0x4000) { so -= 0x4000; sp++; }
		d0 += 512;
		if (d0 >= 0x4000) {                  // следующая страница холста, после 511-й строки — первая
			d0 = 0;
			dp++;
			if (dp == (uint8_t)(hp + 16)) dp = hp;
		}
	}
}

uint8_t fv_begin(void) __banked
{
	int16_t lo = -bv_cam(0), top = -bv_cam(1), hi = lo + SCREEN_W - 1, bot = top + VIEW_H - 1;
	if (lo < vx_lo) lo = vx_lo;              // окно — в нарисованном (оно всегда там после bv_draw)
	if (hi > vx_hi) hi = vx_hi;
	if (top < vy_lo) top = vy_lo;
	if (bot > vy_hi) bot = vy_hi;
	lo &= ~1; hi |= 1;
	r_lo = lo; r_hi = hi; r_top = top; r_bot = bot;
	if (!dl_ok || lo > hi || top > bot) { r_lo = 1; r_hi = 0; return 0; }
	rcopy(vis_pg, FXS, lo, hi, top, bot);
	return 1;
}

void fv_show(uint8_t page, uint8_t n, int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked
{
	lo &= ~1; hi |= 1;
	if (lo < r_lo) lo = r_lo;
	if (hi > r_hi) hi = r_hi;
	if (top < r_top) top = r_top;
	if (bot > r_bot) bot = r_bot;
	if (lo > hi || top > bot) return;
	uint8_t hp = vis_pg ^ CANVAS_X;
	rcopy(FXS, hp, lo, hi, top, bot);
	far_t a = FAR(page + 2, TV_FX + 2);
	for (uint8_t i = 0; i < n; i++, a += 4 + TE_SIZE) {
		uint8_t e[4 + TE_SIZE];
		far_read(a, e, sizeof e);
		blit(hp, e);
	}
	rcopy(hp, vis_pg, lo, hi, top, bot);
}
