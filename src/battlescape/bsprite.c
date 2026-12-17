// Спрайт юнита по частям (банк 20 — в банках боя места нет): порт UnitSprite (REF/OpenXcom/src/Battlescape/UnitSprite.cpp)
// для юнитов с предметами в руках — drawRoutine0 (бойцы X-COM, сектоиды, мутоны 10, акванавты 13,
// наземные TFTD 14, акватоиды 15; :209-591), drawRoutine1 (флоатеры, :597-751), drawRoutine4
// (эфириалы, мирные — предмет поверх собранного кадра, :854-990), drawRoutine6 (змеелюди,
// :1024-1215) и sortRifles (:1505-1529). Остальные процедуры — один собранный кадр ASHEET
// (конвертер, UnitFrames.cs), крупные — четыре четверти.
//
// Оригинал собирает юнита на каждом кадре из частей листа (ноги, торс, руки, кадры HANDOB); здесь
// сборка — при смене позы (направление, фаза ходьбы, колено, прицел, предметы): список частей с
// записями для блита и сдвигами ложится в третью рабочую страницу (loader.h TV_UPD), вид (bview.c)
// только выкладывает его в дисплей-лист. Кадры листа частей (armors.parts, BattleData.cs) берутся
// прямо из страниц листа: заголовок SPRSET -> запись для блита, как loader.c tile_entry.
//
// Позы оригинала (BattleUnit::_status): STATUS_WALKING — юнит идёт (bwalk.c wk_u, фаза
// getWalkingPhase = _walkPhase % 8), STATUS_AIMING — RU_AIM (us_aim: BattleUnit::aim, ставит
// ProjectileFlyBState перед выстрелом и снимает после попадания), колено — RU_KNEEL.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "far.h"
#include "pages.h"
#include "res.h"
#include "sfx.h"
#include "res_ids.h"
#include "rules.h"
#include "loader.h"
#include "units.h"
#include "bview.h"
#include "bwalk.h"
#include "bsprite.h"
#include "state.h"
#include "pathfind.h"
#include "mapgen.h"

// Память банка (build.ps1 ram = #B800)
// Поза, по которой собрана запись юнита: направление, флаги, лист, руки, фаза ходьбы, затем из
// юнита (units.h) активная рука и рост стоя
#define KEY_N 8
static uint8_t __at(0xB800) key[MAX_BUNITS][KEY_N];   // до #B940
static uint8_t __at(0xB940) us_pg;               // рабочая страница боя
static uint8_t __at(0xB941) sh_pg;               // страница листа частей собираемого юнита
static uint16_t __at(0xB942) sh_n;               //   и кадров в нём
static uint8_t __at(0xB944) us_fl;               // флаги листа (SHI_*)
static uint8_t __at(0xB980) out[UPD_SIZE];       // собираемая запись (число частей и части)
// Логические части позы: 0 левая рука, 1 правая, 2 ноги, 3 торс, 4 предмет в правой, 5 в левой.
// Кадр — номер в листе частей; у предмета — IT | запись TL_HAND (слот * 8 + направление)
static uint16_t __at(0xB9C0) lf[6];
static int8_t __at(0xB9D0) lx[6];
static int8_t __at(0xB9D8) ly[6];
// Высота пола под юнитом (Map::getTerrainLevel, calculateWalkingOffset :1457): у кого какая собрана, и карта
static int8_t __at(0xBA00) tlv[MAX_BUNITS];   // до #BA28
static far_t __at(0xBA28) us_cells;
static uint8_t __at(0xBA2C) us_sx;
static uint8_t __at(0xBA2D) us_sy;
static int8_t __at(0xBA2E) us_tl;          // высота собираемого
#define NO  0xFFFF
#define IT  0x8000
#define ASH 0x4000                               // торс — собранный кадр TL_ASH (процедура 4)

// Порядок частей по направлению (switch (unitDir) процедур). drawRoutine0 :545-582 — ряды 8..10:
// направления 3, 5, 7 с двуручным в руках, когда юнит не целится
static const uint8_t ord0[11][6] = {
	{ 4, 5, 0, 2, 3, 1 }, { 0, 2, 5, 3, 4, 1 }, { 0, 2, 3, 5, 4, 1 }, { 2, 3, 0, 1, 4, 5 },
	{ 2, 1, 3, 0, 4, 5 }, { 1, 2, 4, 5, 3, 0 }, { 1, 4, 5, 2, 3, 0 }, { 4, 5, 0, 1, 2, 3 },
	{ 2, 3, 0, 4, 5, 1 }, { 1, 2, 3, 0, 4, 5 }, { 1, 4, 5, 0, 2, 3 },
};
// drawRoutine1 :733-743 (ног нет — 2 пропускается)
static const uint8_t ord1[8][6] = {
	{ 4, 5, 0, 3, 1, 2 }, { 0, 3, 1, 4, 5, 2 }, { 0, 3, 1, 4, 5, 2 }, { 3, 0, 1, 4, 5, 2 },
	{ 3, 0, 1, 4, 5, 2 }, { 1, 3, 0, 4, 5, 2 }, { 1, 4, 5, 3, 0, 2 }, { 1, 4, 5, 0, 3, 2 },
};
// drawRoutine6 :1196-1206
static const uint8_t ord6[8][6] = {
	{ 4, 5, 0, 2, 3, 1 }, { 0, 2, 5, 3, 4, 1 }, { 0, 2, 3, 1, 4, 5 }, { 2, 3, 0, 1, 4, 5 },
	{ 1, 2, 3, 0, 4, 5 }, { 1, 2, 3, 0, 4, 5 }, { 1, 2, 4, 5, 3, 0 }, { 4, 5, 0, 1, 2, 3 },
};
// drawRoutine4 :974-984 (тело — 3)
static const uint8_t ord4[8][6] = {
	{ 5, 4, 3, 0, 0, 0 }, { 5, 3, 4, 0, 0, 0 }, { 3, 5, 4, 0, 0, 0 }, { 3, 4, 5, 0, 0, 0 },
	{ 3, 4, 5, 0, 0, 0 }, { 4, 3, 5, 0, 0, 0 }, { 4, 3, 5, 0, 0, 0 }, { 4, 5, 3, 0, 0, 0 },
};

// Сдвиги предметов (UnitSprite.cpp:282-295): offX/offY — двуручное при прицеливании, offX2/offY2 —
// в левой руке, offX3..offX5 — мутон, offX6/offY6 — двуручное в левой при прицеливании, offX7 —
// то же у мутона. Процедуры 1, 4, 6 берут те же таблицы, кроме оговорённых (o1x2, o6*)
static const int8_t offX[8] = { 8, 10, 7, 4, -9, -11, -7, -3 }, offY[8] = { -6, -3, 0, 2, 0, -4, -7, -9 };
static const int8_t offX2[8] = { -8, 3, 5, 12, 6, -1, -5, -13 }, offY2[8] = { 1, -4, -2, 0, 3, 3, 5, 0 };
static const int8_t offX3[8] = { 0, 0, 2, 2, 0, 0, 0, 0 }, offY3[8] = { -3, -3, -1, -1, -1, -3, -3, -2 };
static const int8_t offX4[8] = { -8, 2, 7, 14, 7, -2, -4, -8 }, offY4[8] = { -3, -3, -1, 0, 3, 3, 0, 1 };
static const int8_t offX5[8] = { -1, 1, 1, 2, 0, -1, 0, 0 }, offY5[8] = { 1, -1, -1, -1, -1, -1, -3, 0 };
static const int8_t offX6[8] = { 0, 6, 6, 12, -4, -5, -5, -13 }, offY6[8] = { -4, -4, -1, 0, 5, 0, 1, 0 };
static const int8_t offX7[8] = { 0, 6, 8, 12, 2, -5, -5, -13 }, offY7[8] = { -4, -6, -1, 0, 3, 0, 1, 0 };
static const int8_t o1x2[8] = { -8, 3, 7, 13, 6, -3, -5, -13 }, o1y2[8] = { 1, -4, -1, 0, 3, 3, 5, 0 };   // :612
static const int8_t o6x[8] = { 8, 10, 5, 2, -8, -10, -5, -2 }, o6y[8] = { -6, -3, 0, 0, 2, -3, -7, -9 };   // :1041
static const int8_t o6x2[8] = { -8, 2, 7, 13, 7, 0, -3, -15 };                                             // :1043
static const int8_t o6ys[8] = { 2, 1, 1, 0, 0, 0, 0, 0 };                                                  // yoffStand
static const int8_t o6yw[8] = { 3, 3, 2, 1, 0, 0, 1, 2 };                                                  // yoffWalk
// Качание торса при ходьбе (:279-281): обычное, мутон, акватоид
static const int8_t yoffWalk[8] = { 1, 0, -1, 0, 1, 0, -1, 0 };
static const int8_t mutonYoff[8] = { 1, 1, 0, 0, 1, 1, 0, 0 };
static const int8_t aquaYoff[8] = { 1, 0, 0, 1, 2, 1, 0, 0 };
// Флоатер: 5 кадров полёта на 8 фаз — walkPhase / 1.6 с усечением (:634)
static const uint8_t floatPh[8] = { 0, 0, 1, 1, 2, 3, 3, 4 };

// Часть из записи для блита в дальней памяти (собранный кадр, кадр предмета, кадр падения)
static void put_te(far_t src, int8_t dx, int8_t dy)
{
	uint8_t *p = out + 1 + out[0] * UPD_PART;
	far_read(src, p, TE_SIZE);
	if (!p[7]) return;                           // пустой кадр
	p[8] = (uint8_t)dx; p[9] = (uint8_t)(dy + us_tl);
	out[0]++;
}

// Часть из листа частей: запись SPRSET кадра fr (x, y, w, h, смещение/2) -> запись для блита
// (loader.c tile_entry): [0] страница, [1..2] смещение, [3] w/2 - 1, [4] h, [5] x, [6] y, [7] w
static void put_raw(uint16_t fr, int8_t dx, int8_t dy)
{
	uint16_t n = sh_n;
	if (fr >= n) return;
	uint8_t *p = out + 1 + out[0] * UPD_PART, e[6];
	far_t phys = FAR(sh_pg, 0);
	far_read(phys + 4 + (uint32_t)fr * 6, e, 6);
	if (!e[2]) return;
	far_t src = phys + 4 + (uint32_t)n * 6 + ((uint32_t)((uint16_t)e[4] | ((uint16_t)e[5] << 8)) << 1);
	uint16_t so = FAR_OFFS(src);
	p[0] = FAR_PAGE(src); p[1] = (uint8_t)so; p[2] = (uint8_t)(so >> 8);
	p[3] = (uint8_t)(e[2] / 2 - 1); p[4] = e[3];
	p[5] = e[0]; p[6] = e[1]; p[7] = e[2];
	p[8] = (uint8_t)dx; p[9] = (uint8_t)(dy + us_tl);
	out[0]++;
}

static far_t ash_at(uint8_t s, uint8_t f)
{
	return FAR(us_pg + 1, TL_ASH) + (uint16_t)((s - 1) * ASH_N + f) * TE_SIZE;
}

// Предмет: слот (номер + 1) и направление кадра HANDOB
static void item(uint8_t k, uint8_t h, uint8_t dir, int8_t x, int8_t y)
{
	lf[k] = IT | (uint16_t)(((h & 0x7F) - 1) * 8 + dir);
	lx[k] = x; ly[k] = y;
}

static void part(uint8_t k, uint16_t f)
{
	lf[k] = f; lx[k] = 0; ly[k] = 0;
}

// Сдвиги башни по направлению корпуса: drawRoutine11 offTurretX / offTurretYBelow (UnitSprite.cpp:1364-1366),
// drawRoutine2 у ховертанка offX / offy (:764-765)
static const int8_t tur_x[8] = { -2, -6, -5, 0, 5, 6, 2, 0 }, tur_y[8] = { -11, -13, -16, -16, -16, -13, -11, -12 };
static const int8_t hov_x[8] = { -2, -7, -5, 0, 5, 7, 2, 0 }, hov_y[8] = { -1, -3, -4, -5, -4, -3, -1, -1 };

// Собрать юнита i по записи вида r и позе k (ключ: руки — k[3..4], фаза ходьбы k[5] — #FF стоит,
// активная рука k[6] — 1 правая, рост стоя k[7])
static void compose(uint8_t i, const runit_t *r, const uint8_t *k)
{
	const uint8_t *h = k + 3;
	uint8_t ph = k[5];
	uint8_t d = r->dir & 7, fl = r->flags, s = r->sheet;
	out[0] = 0;
	if (!(fl & RU_ALIVE)) goto done;
	if (s == ASH_VFALL) { put_te(FAR(us_pg + 1, TL_ADIE), 0, 0); goto done; }   // падает (bdie.c)
	if (fl & RU_BIG) {                           // четверти 2x2: стоя d * 4 + q (ходьбы нет)
		if (!s) goto done;
		for (uint8_t q = 0; q < 4; q++) put_te(ash_at(s, (uint8_t)(d * 4 + q)), 0, 0);
		uint8_t tt = k[6];
		if (tt & U_TURRET) {                     // башня техники: кадр 32 + её направление — записи 4 (с частью 3) и 5 (с частью 0)
			far_t f = ash_at(s, (uint8_t)(32 + ((d + tt) & 7)));
			if (far_byte(FAR(us_pg + 1, TL_SHI) + s * 4) == 11) {   // drawRoutine11 :1382-1393 (YAbove = YBelow + 16)
				put_te(f, tur_x[d], tur_y[d]);
				put_te(f, tur_x[d], (int8_t)(tur_y[d] + 16));
			} else if (far_byte(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, fly)))
				put_te(f, hov_x[d], (int8_t)(hov_y[d] - 4));   // drawRoutine2 :786-800, ховертанк
			else put_te(f, 0, -4);
		}
		goto done;
	}
	uint8_t si[4];
	far_read(FAR(us_pg + 1, TL_SHI) + s * 4, si, 4);
	uint8_t rt = si[0], walk = ph != 0xFF, kn = (fl & RU_KNEEL) != 0, aim = (fl & RU_AIM) != 0;
	uint8_t raw = si[1] != PG_NONE && rt != 4;
	if (!raw && !s) goto done;                   // лист бойца не загружен
	sh_pg = si[1]; us_fl = si[2];
	if (raw) sh_n = far_word(FAR(sh_pg, 0));
	for (uint8_t j = 0; j < 6; j++) lf[j] = NO;
	// sortRifles (:1505-1529): двуручное в одной руке прячет предмет другой, пока не целится; два
	// двуручных — показывается то, что в активной руке
	uint8_t R = h[0], L = h[1], rleft = 0;
	if (R & 0x80) {
		if (L & 0x80) {
			if (k[6] != 1) { R = L; rleft = 1; }
			L = 0;
		} else if (!aim) L = 0;
	} else if ((L & 0x80) && !aim) R = 0;
	uint8_t r2 = R & 0x80, l2 = L & 0x80, d2 = (uint8_t)((d + 2) & 7);
	const uint8_t *ord;
	if (!raw) {                                  // собранный кадр (и предметы процедуры 4)
		uint8_t f = walk ? (uint8_t)(8 + d * 8 + ph) : kn ? (uint8_t)(72 + d) : d;
		lf[3] = ASH | f;
		if (rt == 4) {
			if (R) {
				if (aim && r2) item(4, R, d2, offX[d], offY[d]);
				else if (rleft) item(4, R, d, offX2[d], offY2[d]);
				else item(4, R, d, 0, 0);
			}
			if (L) {
				if (aim && l2) item(5, L, d2, offX6[d], offY6[d]);
				else if (!l2) item(5, L, d, offX2[d], offY2[d]);
				else item(5, L, d, 0, 0);
			}
		}
		ord = ord4[d];
	} else if (rt == 1) {                        // drawRoutine1: руки в листе переставлены
		part(0, 8 + d); part(1, d);
		part(3, walk ? 24 + 5 * d + floatPh[ph] : 16 + d);
		if (R) {
			if (aim && r2) item(4, R, d2, offX[d], offY[d]);
			else item(4, R, d, 0, 0);
			if (r2) { part(0, 67 + d); part(1, (aim ? 83 : 75) + d); }
			else part(1, 91 + d);
		}
		if (L) {
			part(0, 67 + d);
			if (!l2) item(5, L, d, o1x2[d], o1y2[d]);
			else { item(5, L, d, 0, 0); part(1, 75 + d); }
			if (aim && l2) { item(5, L, d2, offX6[d], offY6[d]); part(1, 83 + d); }
		}
		ord = ord1[d];
	} else if (rt == 6) {                        // drawRoutine6: змеелюди
		int8_t yw = walk ? o6yw[ph] : 0;
		part(3, 24 + d); part(0, d); part(1, 8 + d);
		part(2, walk ? 32 + 8 * d + ph : 16 + d);
		ly[0] = ly[1] = ly[3] = yw;              // торс и руки качаются (сдвиг вбок оригинал затирает)
		if (R) {
			if (aim && r2) item(4, R, d2, o6x[d], o6y[d]);
			else item(4, R, d, 0, r2 ? 0 : o6ys[d]);
			if (r2) { part(0, 107 + d); part(1, (aim ? 123 : 115) + d); }
			else part(1, 99 + d);
			if (walk) { ly[4] = yw; ly[1] = yw; if (r2) ly[0] = yw; }
		}
		if (L) {
			part(0, 107 + d);
			if (!l2) item(5, L, d, o6x2[d], offY2[d]);
			else { item(5, L, d, 0, 0); part(1, 115 + d); }
			if (aim && l2) { item(5, L, d2, offX6[d], offY6[d]); part(1, 123 + d); }
			if (walk) { ly[0] = yw; ly[5] = offY2[d] + yw; if (l2) ly[1] = yw; }
		}
		if (!walk) ly[0] = ly[1] = ly[3] = 0;
		ord = ord6[d];
	} else {                                     // drawRoutine0 и родня (10, 13, 14, 15)
		uint8_t xc = us_fl & SHI_XCOM, mut = rt == 10;
		uint16_t a1, l2h, a2, sh;                // rarm1H, larm2H, rarm2H, rarmShoot (:226-273)
		if (rt <= 10) { a1 = 232; l2h = 240; a2 = 248; sh = 256; }
		else { a1 = 248; l2h = 232; a2 = 240; sh = 240; }
		uint16_t torso;                          // мужской и женский торс (:221-274, 310-332)
		uint8_t tftd = res_game() == 2;
		uint8_t helm = tftd && bat_depth();     // _helmet (Map.cpp:1542): бой под водой
		if (xc) {                                // лист бойца: торс переложен в 24.., в шлеме — 267.., женский
			torso = 24;                          //   — 267.. у UFO, 278.. у TFTD (BattleData.cs)
			uint8_t sol = far_byte(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, sol));
			uint8_t fem = sol != 0xFF &&
				(far_byte(FAR(SOLDIER_PAGE, 0) + (uint16_t)sol * sizeof(soldier_t) + offsetof(soldier_t, look)) & SF_FEMALE);
			if (helm) { if (sh_n >= 275) torso = 267; }
			else if (fem && sh_n >= (tftd ? 286 : 275)) torso = tftd ? 278 : 267;
		}
		else if (rt <= 10) torso = (us_fl & SHI_FEMALE) && rt == 0 ? 267 : 32;
		else if (rt == 13) torso = (us_fl & SHI_FEMALE) ? (helm ? 286 : 262) : (helm ? 32 : 270);
		else torso = (us_fl & SHI_FEMALE) && tftd ? 262 : 32;
		int8_t bob = 0;                          // torsoHandsWeaponY
		if (walk) {
			bob = mut ? mutonYoff[ph] : (rt == 13 || rt == 14) ? yoffWalk[ph] + 1 : rt == 15 ? aquaYoff[ph] : yoffWalk[ph];
			part(2, 56 + 24 * d + ph); part(0, 40 + 24 * d + ph); part(1, 48 + 24 * d + ph);
			if (mut && d == 3) ly[0] = -1;
		} else {
			part(2, (kn ? (xc ? 32 : 24) : 16) + d); part(0, d); part(1, 8 + d);
		}
		part(3, torso + d);
		ly[3] = bob;
		if (R) {                                 // :376-439
			if (aim && r2) item(4, R, d2, offX[d], offY[d]);
			else if (mut) item(4, R, d, r2 ? offX3[d] : offX5[d], r2 ? offY3[d] : offY5[d]);
			else item(4, R, d, 0, 0);
			if (r2) { part(0, l2h + d); part(1, (aim ? sh : a2) + d); }
			else part(1, (mut ? a2 : a1) + d);
			if (walk) { ly[4] += bob; ly[1] = bob; if (r2) ly[0] = bob; }
		}
		if (L) {                                 // :441-489
			part(0, l2h + d);
			if (!l2) item(5, L, d, mut ? offX4[d] : offX2[d], mut ? offY4[d] : offY2[d]);
			else { item(5, L, d, 0, 0); part(1, a2 + d); }
			if (aim && l2) { item(5, L, d2, mut ? offX7[d] : offX6[d], mut ? offY7[d] : offY6[d]); part(1, sh + d); }
			if (walk) { ly[5] += bob; ly[0] = bob; if (l2) ly[1] = bob; }
		}
		if (kn) {                                // :491-509 — у акванавта торс короче
			int8_t ky = rt == 13 ? 5 : 4;
			ly[0] = ly[1] = ly[3] = ky;
			ly[4] += ky; ly[5] += ky;
		} else if (!walk) ly[0] = ly[1] = ly[3] = 0;
		// предметы — на рост бойца 22, у низких пришельцев ниже (:517-525)
		int8_t hs = (int8_t)(22 - k[7]);
		ly[4] += hs; ly[5] += hs;
		if (!R && mut && walk && d == 2) lx[1] = 10 - 16;   // «fix the errant muton arm» (:539)
		ord = ord0[!aim && (r2 || l2) && (d & 1) && d >= 3 ? 8 + ((d - 3) >> 1) : d];
	}
	for (uint8_t j = 0; j < 6; j++) {
		uint8_t c = ord[j];
		uint16_t f = lf[c];
		if (f == NO) continue;
		lf[c] = NO;                              // процедура 4: ряд добит нулями
		if (f & IT) put_te(FAR(us_pg + 1, TL_HAND) + (uint16_t)(f & 0x7F) * TE_SIZE, lx[c], ly[c]);
		else if (f & ASH) put_te(ash_at(s, (uint8_t)f), lx[c], ly[c]);
		else put_raw(f, lx[c], ly[c]);
	}
done:
	far_write(FAR(us_pg + 2, TV_UPD) + (uint16_t)i * UPD_SIZE, out, 1 + out[0] * UPD_PART);
}

// Высота пола клетки (Tile::getTerrainLevel): меньший T_Level пола и объекта (0..−24); у крупного — наименьшая
// из четырёх (Map::getTerrainLevel :1485-1500)
static int8_t tlevel(uint8_t x, uint8_t y, uint8_t z, uint8_t big)
{
	int8_t lo = 0;
	for (uint8_t q = 0; q < (big ? 4 : 1); q++) {
		uint8_t cx = (uint8_t)(x + (q & 1)), cy = (uint8_t)(y + (q >> 1)), c[4];
		if (cx >= us_sx || cy >= us_sy) continue;
		far_read(us_cells + ((uint32_t)(((uint16_t)z * us_sy + cy) * us_sx + cx) << 2), c, 4);
		for (uint8_t k = 0; k < 4; k += 3) {
			if (!c[k]) continue;
			int8_t t = (int8_t)far_byte(FAR(us_pg, PF_TLEVEL) + c[k]);
			if (t < lo) lo = t;
		}
	}
	return lo;
}

// Поза юнита i: запись вида, руки, фаза ходьбы; собрать, если она не та, по которой собран
static void one(uint8_t i)
{
	runit_t r;
	uint8_t k[KEY_N + 1], wu = wk_u, ph = 0xFF;
	if (wu == i) ph = wk_ph & 7;                 // сравнение параметра — до вызовов (SDCC 4.5)
	far_read(FAR(us_pg + 1, TL_RUNITS) + (uint16_t)i * sizeof r, &r, sizeof r);
	far_read(FAR(us_pg + 1, TL_UHS) + (uint16_t)i * 2, k + 3, 2);
	// рост и активную руку юниту ставят после первой записи вида (stats_crew) — они тоже в ключе:
	// hand, done, h_stand (units.h) одним чтением, done затирается ростом
	_Static_assert(offsetof(unit_t, h_stand) == offsetof(unit_t, hand) + 2, "unit_t: hand, done, h_stand");
	far_read(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, hand), k + 6, 3);
	k[7] = k[8];
	if (r.flags & RU_BIG) k[6] = far_byte(UNITS_FAR + (uint16_t)i * sizeof(unit_t) + offsetof(unit_t, h_kneel));   // башня (U_TURRET)
	k[0] = r.dir; k[1] = r.flags; k[2] = r.sheet; k[5] = ph;
	uint8_t s = r.sheet;
	int8_t tl = us_sx ? tlevel(r.x, r.y, r.z, r.flags & RU_BIG) : 0;   // ступени, ящики — юнит выше
	if (s != ASH_VFALL && !memcmp(key[i], k, KEY_N) && tl == tlv[i]) return;   // кадр падения меняется под тем же ключом
	memcpy(key[i], k, KEY_N);
	tlv[i] = tl;
	us_tl = tl;
	compose(i, &r, k);
	us_tl = 0;
}

void us_reset(uint8_t page) __banked
{
	us_pg = page;
	us_sx = 0; us_tl = 0;                        // карты ещё нет (us_sync возьмёт); память банка не обнулена
	memset(key, 0xFF, sizeof key);               // направление #FF не бывает
}

void us_sync(uint8_t page, uint8_t n) __banked
{
	uint8_t m = n > MAX_BUNITS ? MAX_BUNITS : n;  // сравнение после вызовов — копия (SDCC 4.5)
	us_pg = page;
	us_cells = mapgen_cells(); us_sx = (uint8_t)mapgen_sx(); us_sy = (uint8_t)mapgen_sy();
	for (uint8_t i = 0; i < m; i++) one(i);
}

void us_one(uint8_t i) __banked
{
	if (i < MAX_BUNITS) one(i);
}

// Первый кадр падения в листе частей (drawRoutine0 :223-266, 1 :607, 6 :1034)
static uint16_t die_frame(uint8_t rt)
{
	if (rt == 1) return 64;
	if (rt == 6) return 96;
	if (rt <= 10) return 264;
	if (rt == 13 && res_game() == 2) return 259;
	return 256;
}

uint8_t us_sheet(uint8_t page, uint8_t s, uint16_t res, uint16_t armor, uint8_t size, uint8_t *pg, uint8_t *np) __banked
{
	rtab_t t;
	uint8_t si[4], sz = size, ss = s, pp = page;   // параметры — после вызовов: копии (SDCC 4.5)
	uint16_t parts = 0;
	si[0] = 0; si[1] = PG_NONE; si[2] = 0; si[3] = 0;
	if (rtab_open(RES_RULE_ARMORS, &t) && armor < t.n) {
		si[0] = (uint8_t)rtab_word(&t, armor, offsetof(r_armors_t, drawing_routine));
		if ((uint8_t)rtab_word(&t, armor, offsetof(r_armors_t, forced_torso)) == 2) si[2] = SHI_FEMALE;
		if (sz == 1) parts = rtab_word(&t, armor, offsetof(r_armors_t, parts));
	}
	far_t dst = FAR(pp + 1, TL_ASH) + (uint16_t)(ss - 1) * ASH_N * TE_SIZE;
	uint8_t ok;
	if (parts) {                                 // лист частей: в TL_ASH — только кадры падения (bdie.c)
		far_fill(dst, 0, ASH_N * TE_SIZE);
		ok = sheet_load(parts, pg, np, 0, 0, dst);
		if (ok) {
			sheet_more(*pg, die_frame(si[0]), ASH_DIE, dst + ASH_FALL * TE_SIZE);
			si[1] = *pg;
		}
	} else ok = sheet_load(res, pg, np, sz > 1 ? 40 : ASH_N, 0, dst);   // 2x2: 32 «стоя», у техники 32.. — башня
	far_write(FAR(pp + 1, TL_SHI) + ss * 4, si, 4);
	return ok;
}

void us_aim(uint8_t page, uint8_t i, uint8_t n, uint8_t on) __banked
{
	unit_t u;
	runit_t r;
	uint8_t a = on ? RU_AIM : 0, pp = page, ii = i, nn = n;   // параметры — до вызовов (SDCC 4.5)
	far_read(UNITS_FAR + (uint16_t)ii * sizeof u, &u, sizeof u);
	r.x = u.x; r.y = u.y; r.z = u.z; r.dir = u.dir;
	r.flags = (u.alive && u.seen && (u.sheet || u.type == 0xFFFF) ? RU_ALIVE : 0)
		| (u.kneel ? RU_KNEEL : 0) | (u.size > 1 ? RU_BIG : 0) | a;
	r.sheet = u.sheet;
	r.pad[0] = r.pad[1] = 0;
	far_write(FAR(pp + 1, TL_RUNITS) + (uint16_t)ii * sizeof r, &r, sizeof r);
	bv_sync(nn);
	if (r.flags & RU_ALIVE)
		for (uint8_t k = 0; k < u.size * u.size; k++)
			bv_cell((uint8_t)(u.x + (k & 1)), (uint8_t)(u.y + (k >> 1)), u.z);
}
