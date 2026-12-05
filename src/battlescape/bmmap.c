// Мини-карта боя (банк 21): MiniMapState и MiniMapView (REF/OpenXcom/src/Battlescape/MiniMapState.cpp,
// MiniMapView.cpp). Окно на фоне SCANBORD.PCK: вид сверху 221x148 в (48, 16) клетками 4x4 — кадры
// SCANG.DAT (сырой блоб в MCD.PAK, по 16 байт). Центр вида — центр камеры (колонка 27, ряд 18).
// Этажи от нижнего до этажа камеры по очереди: у клетки — части (кадр ScanG + 35, разведанная —
// с тенью min(тень, 7), неразведанная — с тенью 16), видимый юнит (кадр по стороне и размеру,
// у 2x2 — четверть) и предметы на разведанной клетке (кадр 9); юниты, предметы и перекрестие в
// центре мигают тремя кадрами по 125 мс. Кнопки — этаж камеры выше и ниже (центр мини-карты не
// сдвигается), OK; щелчок левой — камера на эту клетку, правой — выход; клавиши ESC и M — выход.
//
// Рисуется рядами клеток: ряд (4 строки) собирается в памяти банка, пока страница кадров SCANG
// подключена в Win3, и копируется на экран (строка экрана — 512 байт, ряд из 4 строк при y = 16 + 4k
// не пересекает страницу). Мигание перерисовывает только клетки юнитов, предметов и перекрестия.
// Чего нет: прокрутка перетаскиванием и колесом (у ZX-мыши нет), красный крупный мирный
// (Pathfinding::red — в данных таких нет), инверсия кнопок TFTD при нажатии (её нет и на панели боя).
#include <stdint.h>
#include <string.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "str_ids.h"
#include "ui.h"
#include "ui_ids.h"
#include "scrdef.h"
#include "text.h"
#include "gfx.h"
#include "input.h"
#include "pages.h"
#include "screens.h"
#include "units.h"
#include "bitems.h"
#include "loader.h"
#include "mapgen.h"
#include "vision.h"
#include "bview.h"
#include "bmmap.h"

#define VX 48                    // MiniMapView(221, 148, 48, 16)
#define VY 16
#define VW 221
#define VH 148
#define NC 56                    // колонок (последняя видна одной точкой)
#define NR 37                    // рядов
#define CC 27                    // колонка и ряд центра: (VW / 4) / 2, (VH / 4) / 2
#define CR 18
#define BW 224                   // строка буфера ряда

extern volatile uint16_t frames;
extern uint8_t pf_page, nunits, bat_still;

// Память банка 21 (build.ps1: ram с #B400)
static uint8_t __at(0xB400) cbuf[4 * BW];     // ряд клеток: 4 строки
static uint16_t __at(0xB780) sgo[256];        // кадр части миссии: адрес в Win3 (0 — не рисуется)
static uint8_t __at(0xB980) crow[NC * 4];     // клетки ряда одного этажа
static uint8_t __at(0xBA60) frow[NC];         // туман этого ряда
static uint8_t __at(0xBA98) tmp16[16];        // кадр на стыке страниц
#define EN_MAX 96
static uint8_t __at(0xBAA8) ent[EN_MAX * 5];  // юниты и предметы в окне: x, y, z, кадр, шаг (0 — предмет)
static uint8_t __at(0xBC88) n_ent;
static int16_t __at(0xBC89) mm_cx;            // центр мини-карты (Camera::_center)
static int16_t __at(0xBC8B) mm_cy;
static uint8_t __at(0xBC8D) mm_lv;            // этаж камеры
static uint8_t __at(0xBC8E) mm_sx;
static uint8_t __at(0xBC8F) mm_sy;
static uint8_t __at(0xBC90) mm_sz;
static uint8_t __at(0xBC91) mm_fog;
static uint8_t __at(0xBC92) mm_ph;            // кадр мигания 0..2 (_frame)
static uint16_t __at(0xBC93) mm_t;            // кадр таймера мигания
static far_t __at(0xBC95) mm_cells;
static far_t __at(0xBC99) sg_phys;            // кадры SCANG (0 — нет ресурса)
static uint16_t __at(0xBC9D) sg_n;
static uint8_t __at(0xBC9F) sg_cur;           // подключённая в Win3 страница кадров (#FF — никакая)
static uint8_t __at(0xBCA0) lut_sh;           // тень, под которую собрана lut (#FF — никакая)
static uint8_t __at(0xBD00) lut[256];         // точка -> точка с тенью lut_sh (StandardShade)
static uint8_t __at(0xBE00) sgp[256];         // страница кадра части (#FF — кадр на стыке страниц)

// MiniMapState.cpp:52-56; TFTD — interfaces.rul minimap (кнопки 24x12 справа, этаж вверху)
static const wdef_t w_ufo[] = {
	IMG(0, 0, 320, 200, RES_SCANBORD_PCK),
	CUSR(VX, VY, VW, VH, DYN(1), A_CUSTOM, 5),
	CUS(281, 75, 28, 16, DYN(0), A_NONE, 0),
	HOT(24, 62, 18, 20, A_CUSTOM, 1, 0),
	HOT(24, 88, 18, 20, A_CUSTOM, 2, 0),
	HOT(275, 145, 32, 32, A_CUSTOM, 3, ESC),
};
static const wdef_t w_tftd[] = {
	IMG(0, 0, 320, 200, RES_SCANBORD_PCK),
	CUSR(VX, VY, VW, VH, DYN(1), A_CUSTOM, 5),
	CUS(282, 28, 28, 16, DYN(0), A_NONE, 0),
	HOT(280, 98, 24, 12, A_CUSTOM, 1, 0),
	HOT(280, 115, 24, 12, A_CUSTOM, 2, 0),
	HOT(280, 144, 24, 12, A_CUSTOM, 3, ESC),
};
static const scr_t tab_ufo = SCR(SCR_MINIMAP, UI_SCR_MINIMAP, RES_PAL_BATTLESCAPE, RES_SCANBORD_PCK, SF_RAWPAL, w_ufo);
static const scr_t tab_tftd = SCR(SCR_MINIMAP, UI_SCR_MINIMAP, RES_PAL_BATTLESCAPE, RES_SCANBORD_PCK, SF_RAWPAL, w_tftd);

uint8_t mm_get(sdef_t *s, wdef_t *w) __banked
{
	return scr_find(res_game() == 2 ? &tab_tftd : &tab_ufo, 1, SCR_MINIMAP, s, w);
}

// Кадр SCANG: указатель в Win3 (страница подключается), на стыке страниц — копия
static const uint8_t *frame(uint16_t f)
{
	if (f >= sg_n) return 0;
	far_t a = sg_phys + (uint32_t)f * 16;
	uint16_t o = FAR_OFFS(a);
	if (o > 0x3FF0) { far_read(a, tmp16, 16); return tmp16; }
	uint8_t pg = FAR_PAGE(a);
	if (pg != sg_cur) { pg_map3(pg); sg_cur = pg; }
	return (const uint8_t *)(0xC000 + o);
}

// Surface::blitNShade (StandardShade): непрозрачная точка — на shade темнее в своём блоке из 16, за
// край блока — цвет 15 блока. Таблица — под тень клетки; пересобирается, только когда тень сменилась
static void lut_set(uint8_t shade)
{
	if (shade == lut_sh) return;
	lut_sh = shade;
	uint8_t v = 0;
	do {
		uint8_t n = (uint8_t)((v & 15) + shade);
		lut[v] = n > 15 ? (uint8_t)(v | 15) : (uint8_t)(v + shade);
	} while (++v);
}

static void blit(const uint8_t *s, uint8_t *d)
{
	for (uint8_t r = 0; r < 4; r++, s += 4, d += BW) {
		uint8_t v;
		if ((v = s[0])) d[0] = lut[v];
		if ((v = s[1])) d[1] = lut[v];
		if ((v = s[2])) d[2] = lut[v];
		if ((v = s[3])) d[3] = lut[v];
	}
}

// Неразведанное (тень 16): любая непрозрачная точка — цвет 15 своего блока
static void blit16(const uint8_t *s, uint8_t *d)
{
	for (uint8_t r = 0; r < 4; r++, s += 4, d += BW) {
		uint8_t v;
		if ((v = s[0])) d[0] = v | 15;
		if ((v = s[1])) d[1] = v | 15;
		if ((v = s[2])) d[2] = v | 15;
		if ((v = s[3])) d[3] = v | 15;
	}
}

// Без тени: разведанное днём, юнит, предмет
static void blit0(const uint8_t *s, uint8_t *d)
{
	if (!s) return;
	for (uint8_t r = 0; r < 4; r++, s += 4, d += BW) {
		uint8_t v;
		if ((v = s[0])) d[0] = v;
		if ((v = s[1])) d[1] = v;
		if ((v = s[2])) d[2] = v;
		if ((v = s[3])) d[3] = v;
	}
}

// Перекрестие в центре (MiniMapView::draw: четыре отрезка по 3 точки цвета 1 + _frame * 3)
static const uint8_t cross[24] = {
	105, 69, 106, 70, 107, 71,  111, 71, 112, 70, 113, 69,
	105, 77, 106, 76, 107, 75,  113, 77, 112, 76, 111, 75,
};

// Собрать колонки c0..c1 ряда cy и вывести на экран
static void row_draw(uint8_t cy, uint8_t c0, uint8_t c1)
{
	uint8_t x0 = c0 * 4, w = (uint8_t)(c1 * 4 + 4 - x0), old = pg_win3();
	if (x0 + w > VW) w = VW - x0;
	for (uint8_t r = 0; r < 4; r++) memset(cbuf + r * BW + x0, 15, w);   // drawRect(0, 0, w, h, 15)
	int16_t my = mm_cy - CR + cy, mx0 = mm_cx - CC;
	int16_t a = mx0 + c0, b = mx0 + c1;          // клетки ряда на карте
	if (a < 0) a = 0;
	if (b >= mm_sx) b = mm_sx - 1;
	if (my >= 0 && my < mm_sy && a <= b && sg_phys) {
		uint8_t n = (uint8_t)(b - a + 1), ca = (uint8_t)(a - mx0);
		for (uint8_t z = 0; z <= mm_lv; z++) {
			uint16_t ci = ((uint16_t)z * mm_sy + (uint16_t)my) * mm_sx + (uint16_t)a;
			far_read(mm_cells + (uint32_t)ci * 4, crow, (uint16_t)n * 4);
			if (mm_fog != PG_NONE) far_read(FAR(mm_fog, 0) + ci, frow, n);
			else memset(frow, FOG_C, n);
			const uint8_t *p = crow, *fp = frow;
			uint8_t *d = cbuf + (uint16_t)ca * 4;
			for (uint8_t i = n; i; i--, d += 4) {
				uint8_t fg = *fp++, sh = 16;
				if (fg & FOG_C) { sh = FOG_SHADE(fg); if (sh > 7) sh = 7; }
				if (sh && sh != 16) lut_set(sh);
				for (uint8_t k = 4; k; k--) {
					uint8_t q = *p++;
					if (!q) continue;
					const uint8_t *src = (const uint8_t *)sgo[q];
					if (!src) continue;
					uint8_t pg = sgp[q];
					if (pg == 0xFF) src = frame(sgo[q]);      // кадр на стыке: в sgo — номер
					else if (pg != sg_cur) { pg_map3(pg); sg_cur = pg; }
					if (!sh) blit0(src, d);
					else if (sh == 16) blit16(src, d);
					else blit(src, d);
				}
			}
			// юниты и предметы этого ряда и этажа — после частей (клетки не перекрываются)
			const uint8_t *e = ent;
			for (uint8_t j = 0; j < n_ent; j++, e += 5) {
				uint8_t ez = e[2];
				if (e[1] != (uint8_t)my || ez != z || e[0] < (uint8_t)a || e[0] > (uint8_t)b) continue;
				uint8_t i = (uint8_t)(e[0] - a);
				if (!e[4] && !(frow[i] & FOG_C)) continue;   // предмет — на разведанной клетке
				blit0(frame(e[3] + mm_ph * (e[4] ? e[4] : 1)), cbuf + (uint16_t)(ca + i) * 4);
			}
		}
	}
	if (cy >= 17 && cy <= 19) {
		uint8_t col = (uint8_t)(1 + mm_ph * 3);
		for (uint8_t i = 0; i < 24; i += 2) {
			uint8_t px = cross[i], py = cross[i + 1];
			if ((py >> 2) == cy && px >= x0 && px < x0 + w) cbuf[(py & 3) * BW + px] = col;
		}
	}
	sg_cur = 0xFF;
	for (uint8_t r = 0; r < 4; r++) memcpy(gfx_map(VX + x0, VY + cy * 4 + r), cbuf + r * BW + x0, w);
	pg_map3(old);
}

// Юниты (видимые: свои — всегда) и предметы на полу в окне вида до этажа камеры
static void ent_build(void)
{
	unit_t u;
	uint8_t *e = ent, n = 0;
	int16_t x0 = mm_cx - CC, y0 = mm_cy - CR;
	for (uint8_t i = 0; i < nunits; i++) {
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		uint8_t f = u.faction, s = u.size;
		if (!u.alive || u.z > mm_lv || (f != FACTION_PLAYER && !u.seen)) continue;
		// BattleUnit::getMiniMapSpriteIndex: X-COM 0 (2x2 — 12), пришелец 3 (24), мирный 6 (12)
		uint8_t base = f == FACTION_HOSTILE ? (s > 1 ? 24 : 3) : f == FACTION_NEUTRAL ? (s > 1 ? 12 : 6) : (s > 1 ? 12 : 0);
		for (uint8_t q = 0; q < s * s && n < EN_MAX; q++) {
			uint8_t dx = q % s, dy = q / s;
			int16_t vx = (int16_t)(u.x + dx) - x0, vy = (int16_t)(u.y + dy) - y0;
			if (vx < 0 || vx >= NC || vy < 0 || vy >= NR) continue;
			e[0] = u.x + dx; e[1] = u.y + dy; e[2] = u.z;
			e[3] = (uint8_t)(base + dy * s + dx); e[4] = (uint8_t)(s * s);
			e += 5; n++;
		}
	}
	bitem_t b;
	for (uint16_t i = 0; i < BI_MAX && n < EN_MAX; i++) {
		far_read(FAR(pf_page + 1, TL_BITEMS) + i * sizeof b, &b, sizeof b);
		if (b.owner != BI_GROUND || b.z > mm_lv) continue;
		int16_t vx = (int16_t)b.x - x0, vy = (int16_t)b.y - y0;
		if (vx < 0 || vx >= NC || vy < 0 || vy >= NR) continue;
		e[0] = b.x; e[1] = b.y; e[2] = b.z; e[3] = 9; e[4] = 0;
		e += 5; n++;
	}
	n_ent = n;
}

static void view_draw(void)
{
	for (uint8_t r = 0; r < NR; r++) row_draw(r, 0, NC - 1);
}

// Текст этажа (крупный, высокий контраст: _txtLevel) поверх фона
static void level_draw(void)
{
	int16_t x = res_game() == 2 ? 282 : 281, y = res_game() == 2 ? 28 : 75;
	char s[8];
	gfx_bg(RES_SCANBORD_PCK, x, y, 28, 16);
	uint8_t c = ui_color(UI_EL_TEXTLEVEL, 0);
	tbox_t tb = { x, y, 28, 16, FNT_BIG, c, c, TX_CONTRAST };
	fmt_num(s, mm_lv, 0);
	str_fmt(ui_msg, str_get(STR_LEVEL_SHORT), s, "");
	text_draw(&tb, ui_msg);
}

static void open(void)
{
	res_t r;
	sg_phys = 0; sg_n = 0; sg_cur = 0xFF;
	if (res_find(RES_SCANG_DAT, &r)) { sg_phys = r.phys; sg_n = r.a; }
	// кадр каждой части миссии: ScanG + 35 (TV_SCANG) — страница и адрес в Win3 сразу
	far_read(FAR(pf_page + 2, TV_SCANG), sgo, sizeof sgo);
	lut_sh = 0xFF;
	for (uint16_t p = 0; p < 256; p++) {
		uint16_t f = sgo[p] + 35;
		if (!sgo[p] || f >= sg_n) { sgo[p] = 0; continue; }
		far_t a = sg_phys + (uint32_t)f * 16;
		uint16_t o = FAR_OFFS(a);
		if (o > 0x3FF0) { sgp[p] = 0xFF; sgo[p] = f; continue; }
		sgp[p] = FAR_PAGE(a);
		sgo[p] = 0xC000 + o;
	}
	mm_cells = mapgen_cells();
	mm_sx = (uint8_t)mapgen_sx(); mm_sy = (uint8_t)mapgen_sy(); mm_sz = mapgen_sz();
	mm_fog = vis_fog_page();
	mm_lv = bv_level();
	// Camera::getCenterPosition — клетка в центре окна карты (обратное к bview.c center_at)
	int16_t a = 160 - bv_cam(0), b = 72 - bv_cam(1) + (int16_t)mm_lv * 24;
	mm_cx = (a + 2 * b) >> 5;
	mm_cy = (2 * b - a) >> 5;
	mm_ph = 0;
	mm_t = frames;
	ent_build();
}

uint8_t mm_event(uint8_t ev, uint8_t arg) __banked
{
	switch (ev) {
	case EVT_OPEN: open(); break;
	case EVT_DRAW:
		if (arg == 1) view_draw(); else level_draw();
		break;
	case EVT_TICK: {                         // _timerAnimate (125 мс): мигают юниты, предметы, перекрестие
		uint16_t t = frames;
		if (bat_still || (uint16_t)(t - mm_t) < 6) break;
		mm_t = t;
		mm_ph = mm_ph >= 2 ? 0 : mm_ph + 1;
		int16_t x0 = mm_cx - CC, y0 = mm_cy - CR;
		const uint8_t *e = ent;
		for (uint8_t j = 0; j < n_ent; j++, e += 5) {
			uint8_t c = (uint8_t)(e[0] - x0), r = (uint8_t)(e[1] - y0);
			row_draw(r, c, c);
		}
		for (uint8_t r = CR - 1; r <= CR + 1; r++) row_draw(r, CC - 1, CC + 1);
		break;
	}
	case EVT_KEY:
		if (arg == 'm' || arg == 'M') UI_GO(A_POP, 0);   // keyBattleMap
		break;
	case EVT_BUTTON:
		if (arg == 3 || (arg == 5 && ui_arrow_max)) { UI_GO(A_POP, 0); break; }   // OK или правая кнопка
		if (arg == 1 || arg == 2) {          // btnLevelUpClick / Down: Camera::setViewLevel (центр — тот же)
			uint8_t l = mm_lv;
			if (arg == 1 && l + 1 < mm_sz) l++;
			else if (arg == 2 && l) l--;
			else break;
			mm_lv = l;
			bv_set_level(l, 0);
		} else if (arg == 5) {               // MiniMapView::mouseClick: камера на клетку под точкой
			int16_t x = mm_cx + (cursor_x - VX) / 4 - CC, y = mm_cy + (cursor_y - VY) / 4 - CR;
			if (x < -1) x = -1;
			if (x > mm_sx) x = mm_sx;
			if (y < -1) y = -1;
			if (y > mm_sy) y = mm_sy;
			mm_cx = x; mm_cy = y;
			bv_center(x < 0 ? 0 : x >= mm_sx ? mm_sx - 1 : (uint8_t)x, y < 0 ? 0 : y >= mm_sy ? mm_sy - 1 : (uint8_t)y);
		} else break;
		ent_build();
		ui_dirty(0);
		ui_dirty(1);
		break;
	}
	return 0;
}
