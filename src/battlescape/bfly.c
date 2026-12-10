// Эффекты боя на экране (банк 42; были в bfx.c, банк 32): полёт пули и вспышка попадания, полёт
// брошенного, площадной взрыв, камера за снарядом. Спрайты показываются на чистом фоне (bfxv.c); кадры
// частиц, вспышек и предметов собирает bfx.c (банк 32).
// Пуля (Projectile, REF/OpenXcom/src/Battlescape/Projectile.cpp:52-99, 421-437) — 35 частиц
// 3x3 из BulletSprites (extraSprites Projectiles; тип пули — bulletSprite · 35) на позициях
// траектории position + 1 - i, у каждой тень на полу (Map.cpp:812-858); за тик 1/60 с пуля
// проходит battleFireSpeed (6) + bulletSpeed обоймы и оружия вокселей; у нас тик — кадр 1/50 с,
// шаг · 6/5. Вспышка попадания (ExplosionBState.cpp:145-160, Explosion.cpp) — 10 кадров
// SMOKE.PCK с hitAnimation обоймы (оружия без обоймы), кадр раз в max(1, 50 - 10 · explosionSpeed)
// мс, со сдвигом (-15, -15) от точки (Map.cpp:1235). Траектория — прямая от точки вылета до
// точки попадания (calculateLine по ней же и шёл, bfire.c). Спрайты рисует вид поверх карты
// (bfxv.c): закрытия стенами и проверки isVoxelVisible пока нет.
// Площадной взрыв (X1.PCK) — fx_blast ниже (урон — bexpl.c); у снаряда со взрывчаткой вспышки пули нет.
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "far.h"
#include "pages.h"
#include "memmap.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "music.h"
#include "game.h"
#include "loader.h"
#include "units.h"
#include "bitems.h"
#include "bview.h"
#include "bfxv.h"
#include "bfx.h"
#include "sfx.h"

extern volatile uint16_t frames;         // crt0.s
extern uint8_t split_on;                 // crt0.s: сплит боя включён
extern volatile uint8_t flash_req;       // crt0.s: вспышка взрыва (1 — заказать, 0 — показана)

#define VIEW_H   144                     // окно карты (bview.c)
#define EXP_N    8                       // кадров большого взрыва (Explosion::EXPLODE_FRAMES)
#define EXP_MAX  48                      // облаков на экране (power/5)

// Память банка 42 (build.ps1 ram = #BC00; bfxv.c — с #BD60, bproj.c — с #BF00)
static uint8_t __at(0xBC00) ex_fr[EXP_MAX];          // облака взрыва: кадр (0..7), задержка
static uint8_t __at(0xBC30) ex_dl[EXP_MAX];
static int16_t __at(0xBC60) ex_sx[EXP_MAX];          // мировые экранные x, y
static int16_t __at(0xBCC0) ex_sy[EXP_MAX];
static uint8_t __at(0xBD20) ex_te[EXP_N][TE_SIZE];   // кадры X1.PCK (до #BD60)
static int16_t __at(0xBD70) cs_x;                    // камера выстрела игрока (fx_cam)
static int16_t __at(0xBD72) cs_y;
static uint8_t __at(0xBD74) cs_l;
static uint8_t __at(0xBD75) cs_on;

// Слот кадров с ключом key в таблице (TV_FXB / TV_FXH); #FF — нет
static uint8_t slot_of(far_t base, uint16_t size, uint8_t n, int16_t key)
{
	for (uint8_t k = 0; k < n; k++) {
		int16_t v;
		far_read(base + k * size, &v, 2);
		if (v == key) return k;
	}
	return 0xFF;
}

static void wait_frame(void)
{
	uint16_t f = frames;
	mus_fill();
	while (frames == f) __asm__("halt");
}

// Прямоугольник спрайтов (мировые): накопление и объединение с прошлым
typedef struct { int16_t lo, hi, top, bot; } rect_t;
static void rect_add(rect_t *r, int16_t x, int16_t y, int16_t w, int16_t h)
{
	if (x < r->lo) r->lo = x;
	if (y < r->top) r->top = y;
	if (x + w - 1 > r->hi) r->hi = x + w - 1;
	if (y + h - 1 > r->bot) r->bot = y + h - 1;
}

// Записи спрайтов готовы (n) — на экран их прямоугольник вместе с прошлым (на чистом фоне, bfxv.c)
static void show(uint8_t page, uint8_t n, rect_t *cur, rect_t *prev)
{
	rect_t u = *cur;
	if (prev->lo <= prev->hi) {
		if (prev->lo < u.lo) u.lo = prev->lo;
		if (prev->hi > u.hi) u.hi = prev->hi;
		if (prev->top < u.top) u.top = prev->top;
		if (prev->bot > u.bot) u.bot = prev->bot;
	}
	if (u.lo <= u.hi) fv_show(page, n, u.lo, u.hi, u.top, u.bot);
	*prev = *cur;
}

// Камера на (cx, cy): вид дорисует въехавшие полосы; дальше окна — собирается заново
static void cam_to(int16_t cx, int16_t cy)
{
	int16_t dx = cx - cam_x, dy = cy - cam_y;
	if (dx < -SCREEN_W || dx > SCREEN_W || dy < -VIEW_H || dy > VIEW_H) bv_redraw();
	cam_x = cx; cam_y = cy;
	bv_draw();
}

// Этаж вокселя z на карте из sz этажей
static uint8_t lvl(int16_t z, uint8_t sz)
{
	uint8_t l = z < 0 ? 0 : (uint8_t)(z / 24);
	return l < sz ? l : (uint8_t)(sz - 1);
}

// Снаряд виден отряду (Map::draw _projectileInFOV: ход игрока или клетка снаряда видна — видимости клеток
// у нас нет: стрелок на стороне X-COM или замечен)
static uint8_t in_fov(uint8_t u)
{
	unit_t v;
	far_read(UNITS_FAR + (uint16_t)u * sizeof v, &v, sizeof v);
	return v.faction == FACTION_PLAYER || v.seen;
}

// Камера за снарядом (Map.cpp:531-600, battleSmoothCamera выключен): этаж — верхней точки снаряда
// (bulletHighZ, setMapOffset), голова (getPosition(), мировые экранные hx, hy) за окном карты — скачок
// на ширину или высоту окна (jumpXY), пока не окажется в окне. Сдвинулась — прежние спрайты стереть, вид
// дорисовать, чистый фон снять заново
static void follow(uint8_t page, int16_t hx, int16_t hy, uint8_t hz, rect_t *prev)
{
	int16_t cx = cam_x, cy = cam_y;
	for (uint8_t k = 0; k < 16; k++) {
		int16_t x = hx + cx, y = hy + cy;
		if (x < 0) cx += SCREEN_W;
		else if (x > SCREEN_W) cx -= SCREEN_W;
		else if (y < 0) cy += VIEW_H;
		else if (y > VIEW_H) cy -= VIEW_H;
		else break;
	}
	uint8_t l = bv_level();
	if (cx == cam_x && cy == cam_y && hz == l) return;
	rect_t none;
	none.lo = 1; none.hi = 0;
	show(page, 0, &none, prev);              // прежние спрайты — с экрана
	if (hz != l) bv_set_level(hz, 0);
	cam_to(cx, cy);
	fv_begin();
}

static void put(far_t t3, uint8_t i, int16_t x, int16_t y, const uint8_t *te)
{
	uint8_t e[4 + TE_SIZE];
	e[0] = (uint8_t)x; e[1] = (uint8_t)(x >> 8); e[2] = (uint8_t)y; e[3] = (uint8_t)(y >> 8);
	memcpy(e + 4, te, TE_SIZE);
	far_write(t3 + TV_FX + 2 + (uint16_t)i * sizeof e, e, sizeof e);
}

void fx_shot(const fxshot_t *q) __banked
{
	far_t t3 = FAR(q->page + 2, 0);
	rtab_t t;
	fxp_t p;
	if (!rtab_open(RES_RULE_ITEMS, &t) || q->weapon >= t.n) return;
	fx_params(&t, q->weapon, q->ammo, &p);
	sfx_at((uint8_t)(q->ox >> 4), (uint8_t)(q->oy >> 4));   // панорама — по стрелку (getSoundAngle)
	sfx_bat(p.fsnd);                             // выстрел (ProjectileFlyBState.cpp:353-359)
	rect_t prev, cur;
	prev.lo = 1; prev.hi = 0;
	uint8_t te[TE_SIZE], fol = in_fov(q->shooter);
	fv_begin();
	uint8_t bk = p.bs >= 0 ? slot_of(t3 + TV_FXB, FXB_SIZE, FXB_MAX, p.bs) : 0xFF;
	if (bk != 0xFF) {
		int16_t dx = q->ex - q->ox, dy = q->ey - q->oy, dz = q->ez - q->oz;
		int16_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, az = dz < 0 ? -dz : dz;
		int16_t len = ax > ay ? ax : ay;
		if (az > len) len = az;
		if (!len) len = 1;
		uint8_t rev = dx + dy >= 0;              // Projectile::isReversed: частицы — с дальней
		far_t frm = t3 + TV_FXB + bk * FXB_SIZE + 2;
		uint16_t pos5 = 0;
		for (;;) {
			pos5 += (uint16_t)p.speed * 6;
			int16_t pos = (int16_t)(pos5 / 5);
			uint8_t done = pos >= len;
			if (done) pos = len;
			cur.lo = cur.top = 32767; cur.hi = cur.bot = -32768;
			uint8_t n = 0;
			int16_t hx = 0, hy = 0, hz = 0;      // голова (getPosition()) и верх снаряда (bulletHighZ)
			for (uint8_t k = 0; k < PART_N; k++) {
				uint8_t i = rev ? (uint8_t)(PART_N - 1 - k) : k;
				int16_t ps = pos + 1 - i;
				if (ps < 0) ps = 0;
				if (ps > len) ps = len;
				int16_t vx = q->ox + (int16_t)((int32_t)dx * ps / len);
				int16_t vy = q->oy + (int16_t)((int32_t)dy * ps / len);
				int16_t vz = q->oz + (int16_t)((int32_t)dz * ps / len);
				// x чётный: DMA адресует словами — dl_blit кадр с нечётным x пропускает, а
				// ring_fill с нечётного края заливает узором (P, 0) — пунктир над неразведанным
				int16_t sx = (vx - vy + 16 - 1) & ~1, sxy = (vx + vy + 40) >> 1;
				int16_t fz = vz < 0 ? 0 : vz / 24 * 24;   // тень — на пол этажа (castedShade)
				if (vz > hz) hz = vz;
				if (i == 1) { hx = vx - vy + 16; hy = sxy - vz; }   // ps = pos
				far_read(frm + (PART_N + i) * TE_SIZE, te, TE_SIZE);
				if (te[7]) { put(t3, n++, sx, sxy - fz - 1, te); rect_add(&cur, sx, sxy - fz - 1, 4, 3); }
				far_read(frm + i * TE_SIZE, te, TE_SIZE);
				if (te[7]) { put(t3, n++, sx, sxy - vz - 1, te); rect_add(&cur, sx, sxy - vz - 1, 4, 3); }
			}
			if (fol) follow(q->page, hx, hy, lvl(hz, q->sz), &prev);
			show(q->page, n, &cur, &prev);
			wait_frame();
			if (done) break;
		}
		cur.lo = 1; cur.hi = 0;
		show(q->page, 0, &cur, &prev);           // пуля долетела
	}
	if (p.aoe) return;                           // площадной взрыв — дальше bexpl.c (камера — на него)
	// Попадание (ExplosionBState::init :145-160): камера — на этаж точки попадания (setViewLevel)
	uint8_t hl = lvl(q->ez, q->sz);
	if (hl != bv_level()) {
		bv_set_level(hl, 0);
		bv_draw();
		fv_begin();
	}
	sfx_at((uint8_t)(q->ex >> 4), (uint8_t)(q->ey >> 4));
	sfx_bat(p.hsnd);                             // попадание (ExplosionBState.cpp:168-172)
	if (p.anim >= 0) fx_hit(q->page, q->ex, q->ey, q->ez, p.anim, p.es, HIT_N, 15);
}

// Кадры вспышки (SMOKE.PCK, Map.cpp:1237) или удара (HIT.PCK, :1232 — выше на 10) из слота TV_FXH с
// ключом key в точке (вокселях); n кадров, шаг 50 - 10 · es мс. 0 — слота нет
uint8_t fx_hit(uint8_t page, int16_t ex, int16_t ey, int16_t ez, int16_t key, uint8_t es, uint8_t nf, uint8_t dy) __banked
{
	far_t t3 = FAR(page + 2, 0);
	uint8_t te[TE_SIZE];
	rect_t prev, cur;
	prev.lo = 1; prev.hi = 0;
	uint8_t hk = slot_of(t3 + TV_FXH, FXH_SIZE, FXH_MAX, key);
	if (hk == 0xFF) return 0;
	int16_t sx = (ex - ey + 16 - 15) & ~1, sy = ((ex + ey + 40) >> 1) - ez - dy;
	int16_t ms = 50 - 10 * (int16_t)es;
	uint8_t wait = ms <= 20 ? 1 : (uint8_t)((ms + 19) / 20);
	for (uint8_t f = 0; f < nf; f++) {
		far_read(t3 + TV_FXH + hk * FXH_SIZE + 2 + f * TE_SIZE, te, TE_SIZE);
		cur.lo = sx; cur.top = sy; cur.hi = sx + 31; cur.bot = sy + 39;
		uint8_t n = 0;
		if (te[7]) put(t3, n++, sx, sy, te);
		show(page, n, &cur, &prev);
		for (uint8_t w = 0; w < wait; w++) wait_frame();
	}
	cur.lo = 1; cur.hi = 0;
	show(page, 0, &cur, &prev);
	return 1;
}


// Полёт брошенного (Projectile::move, Map::drawTerrain): кадр FLOOROB предмета в точке дуги со
// сдвигом (-16, -26), за тик 1/60 с — 6 шагов (у нас кадр 1/50 с — 7.2); тень — тот же кадр с оттенком 16
// (blitNShade: точка — последний цвет своего блока из 16) на полу этажа (castedShade; как у пули — этаж
// точки) — bfx.c fl_shade
void fx_throw(const fxthrow_t *q) __banked
{
	far_t t3 = FAR(q->page + 2, 0);
	rtab_t t;
	if (!rtab_open(RES_RULE_ITEMS, &t) || q->item >= t.n || q->n < 2) return;
	int16_t fs = (int16_t)rtab_word(&t, q->item, offsetof(r_items_t, floor_sprite));
	uint8_t te[TE_SIZE];
	if (!fl_frame(q->page, fs, te)) return;  // кадр FLOOROB (bfx.c, банк 32)
	uint8_t sh[TE_SIZE];
	fl_shade(q->page, te, sh);              // тень — копия кадра тёмным (bfx.c)
	sfx_at((uint8_t)(q->ox >> 4), (uint8_t)(q->oy >> 4));
	sfx_batc(SC_ITEM_THROW);                 // ProjectileFlyBState.cpp:329
	rect_t prev, cur;
	prev.lo = 1; prev.hi = 0;
	uint8_t fol = in_fov(q->shooter);
	fv_begin();
	uint16_t i5 = 0;
	int16_t vx, vy;
	for (;;) {
		i5 += 36;
		uint16_t i = i5 / 5;
		uint8_t done = i >= q->n - 1;
		if (done) i = q->n - 1;
		int32_t h = (int32_t)i * ((int32_t)q->r16 - 16 * (int32_t)i) * 64 / q->r16;
		vx = q->ox + (int16_t)((int32_t)q->dx * i * 16 / q->r16);
		vy = q->oy + (int16_t)((int32_t)q->dy * i * 16 / q->r16);
		int16_t vz = q->oz + (int16_t)((int32_t)q->dz * i * 16 / q->r16) + (int16_t)((int32_t)q->z16 * h / (16 * (int32_t)q->r16));
		int16_t sx = (vx - vy + 16 - 16) & ~1, sy = ((vx + vy + 40) >> 1) - vz - 26;
		int16_t fz = vz < 0 ? 0 : vz / 24 * 24, shy = sy + vz - fz;   // тень — на пол этажа
		cur.lo = sx; cur.top = sy; cur.hi = sx + 31; cur.bot = shy + 39;
		uint8_t n = 0;
		if (sh[7]) put(t3, n++, sx, shy, sh);
		put(t3, n++, sx, sy, te);
		// камера — за предметом (у брошенного верх снаряда — одна точка, Map.cpp:507)
		if (fol) follow(q->page, vx - vy + 16, ((vx + vy + 40) >> 1) - vz, lvl(vz, q->sz), &prev);
		show(q->page, n, &cur, &prev);
		wait_frame();
		if (done) break;
	}
	cur.lo = 1; cur.hi = 0;
	show(q->page, 0, &cur, &prev);
	sfx_at((uint8_t)(vx >> 4), (uint8_t)(vy >> 4));   // где упал
	sfx_batc(SC_ITEM_DROP);                  // упал (ProjectileFlyBState.cpp:519)
}

// Площадной взрыв (ExplosionBState::init :115-140, Explosion::animate, Map.cpp:1203-1229): power/5 облаков
// X1.PCK (кадры start..start+7, большие — по середине кадра) в точках со сдвигом до ±power/2 вокселя, каждые
// power/25 штук — на шаг позже; шаг — DEFAULT_ANIM_SPEED / 2 = 50 мс (через кадр то 2, то 3 кадра — от
// начала шага, отрисовка шага теперь меньше кадра). Перед ними — кадр вспышки (setBlastFlash): каждая
// точка карты — первый цвет своего блока из 16; у нас — палитрой от конца панели до разреза следующего
// кадра (crt0.s flash_req), панель не мигает. Кадры X1.PCK блитуются прямо из набора (раньше — копией в
// страницы #1C–#1E, теперь там фон окна, bfxv.c). Подводные кадры (глубина TFTD, frame -= 8) выбирает
// bexpl.c blast_at.
void fx_blast(uint8_t page, int16_t x, int16_t y, int16_t z, uint16_t power, int16_t start) __banked
{
	res_t r;
	sfx_at((uint8_t)(x >> 4), (uint8_t)(y >> 4));
	sfx_batc(power <= 80 ? SC_SMALL_EXPL : SC_LARGE_EXPL);   // ExplosionBState.cpp:131-135
	if (!res_find(RES_X1_PCK, &r)) return;
	uint16_t nfr = far_word(r.phys);
	for (uint8_t f = 0; f < EXP_N; f++) {
		uint8_t *te = ex_te[f], e6[6];
		uint16_t fr = (uint16_t)(start + f);
		te[7] = 0;
		if (fr >= nfr) continue;
		far_read(r.phys + 4 + (uint32_t)fr * 6, e6, 6);
		far_t d = r.phys + 4 + (uint32_t)nfr * 6 + ((uint32_t)(e6[4] | (e6[5] << 8)) << 1);
		te[0] = FAR_PAGE(d); te[1] = (uint8_t)d; te[2] = (uint8_t)(FAR_OFFS(d) >> 8);
		te[3] = (uint8_t)(e6[2] / 2 - 1); te[4] = e6[3]; te[5] = e6[0]; te[6] = e6[1];
		if (e6[3]) te[7] = e6[2];
	}
	uint8_t n = (uint8_t)(power / 5 > EXP_MAX ? EXP_MAX : power / 5), cnt = (uint8_t)(power / 25), dl = 0;
	if (!n) n = 1;
	if (!cnt) cnt = 1;
	int16_t lo = 32767, hi = -32768, top = 32767, bot = -32768;
	for (uint8_t i = 0; i < n; i++) {
		int16_t px = x + (int16_t)rng_range(0, power) - (int16_t)(power / 2);
		int16_t py = y + (int16_t)rng_range(0, power) - (int16_t)(power / 2);
		ex_sx[i] = px - py + 16 - 64;        // кадр 128x64 серединой на точку (Map.cpp:1224)
		ex_sy[i] = ((px + py + 40) >> 1) - z - 32;
		ex_fr[i] = 0; ex_dl[i] = dl;
		if (i > 0 && i % cnt == 0) dl++;
		if (ex_sx[i] < lo) lo = ex_sx[i];
		if (ex_sx[i] + 127 > hi) hi = ex_sx[i] + 127;
		if (ex_sy[i] < top) top = ex_sy[i];
		if (ex_sy[i] + 63 > bot) bot = ex_sy[i] + 63;
	}
	far_t t3 = FAR(page + 2, 0);
	if (split_on) {                          // кадр вспышки — карта без облаков
		flash_req = 1;
		while (flash_req) wait_frame();
	}
	fv_begin();
	uint16_t tm = frames;
	for (uint8_t step = 0;; step++) {
		uint8_t m = 0;
		for (uint8_t i = 0; i < n; i++) {
			uint8_t f = ex_fr[i];
			if (ex_dl[i] || f >= EXP_N || !ex_te[f][7]) continue;
			put(t3, m++, ex_sx[i], ex_sy[i], ex_te[f]);
		}
		fv_show(page, m, lo, hi, top, bot);
		tm += (step & 1) ? 3 : 2;            // 50 мс — 2.5 кадра
		while ((int16_t)(frames - tm) < 0) wait_frame();
		uint8_t live = 0;
		for (uint8_t i = 0; i < n; i++) {    // Explosion::animate
			if (ex_dl[i]) { ex_dl[i]--; live = 1; continue; }
			if (ex_fr[i] < EXP_N) { ex_fr[i]++; if (ex_fr[i] < EXP_N) live = 1; }
		}
		if (!live) break;
	}
	fv_show(page, 0, lo, hi, top, bot);
}

// BattleAction::cameraPosition: запомнена при выстреле игрока (BattlescapeGame::primaryAction :1515,
// launchAction :1593); вернуть — перед следующей пулей очереди и после последней, у ракеты — если точка
// одна (ProjectileFlyBState::think :464-475)
void fx_cam(uint8_t op) __banked
{
	if (op == FC_SAVE) { cs_x = cam_x; cs_y = cam_y; cs_l = bv_level(); cs_on = 1; return; }
	uint8_t on = cs_on, l = cs_l;
	if (op == FC_DROP) { cs_on = 0; return; }
	if (!on) return;
	if (l != bv_level()) bv_set_level(l, 0);
	cam_to(cs_x, cs_y);
}
