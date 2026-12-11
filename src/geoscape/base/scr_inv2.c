// Экран инвентаря (scr_inv.c, банк 27) — вспомогательное (банк 10: банк 27 полон): числа стопок,
// клетки сетки, плашка предупреждения, имена предметов, зарядка, груз корабля; значок взведённой
// гранаты (Inventory::drawPrimers) и кто из юнитов боя открывает инвентарь (hasInventory).
// Память банка 27 отсюда не видна — всё через параметры (стек) и дальнюю память.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "str_ids.h"
#include "ui.h"
#include "ui_ids.h"
#include "text.h"
#include "gfx.h"
#include "state.h"
#include "game.h"
#include "far.h"
#include "pages.h"
#include "../../battlescape/units.h"
#include "../../battlescape/bitems.h"
#include "scr_inv2.h"
#include "../../battlescape/bfx.h"
#include "../../battlescape/bview.h"

// Кадр 6 SCANG.DAT 4x4 — значок взведённой гранаты (Inventory.cpp:1034). SCANG — сырой блоб в MCD.PAK
// (кадры по 16 байт), копия кадра — при запуске (inv_boot).
// Память банка 10 (build.ps1: ram с #BF00)
static uint8_t __at(0xBF00) primer[16];

void inv_boot(void) __banked
{
	res_t r;
	memset(primer, 0, sizeof primer);
	if (res_find(RES_SCANG_DAT, &r) && r.a > 6) far_read(r.phys + 6 * 16, primer, 16);
}

// Inventory::drawPrimers: кадр поверх предмета в углу его спрайта, затемнение Pulsate[шаг]
// (0, 1, 2, 3, 4, 3, 2, 1 — шаг раз в 125 мс). Surface::blitNShade (StandardShade, Surface.cpp:942):
// непрозрачная точка — тот же блок из 16 цветов на shade темнее, за край блока — цвет 15
void inv_primer(int16_t x, int16_t y, uint8_t step) __banked
{
	static const uint8_t pulse[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };
	uint8_t s = pulse[step & 7], old = pg_win3();
	for (uint8_t r = 0; r < 4; r++) {
		if ((uint16_t)(y + r) >= 200) continue;
		uint8_t *p = gfx_map(x, y + r);
		for (uint8_t c = 0; c < 4; c++) {
			uint8_t v = primer[r * 4 + c];
			if (!v || (uint16_t)(x + c) >= 320) continue;
			uint8_t n = (v & 15) + s;
			p[c] = n > 15 ? 15 : (uint8_t)((v & 0xF0) | n);
		}
	}
	pg_map3(old);
}

// Граната ли предмет: 1 — с таймером (BT_GRENADE), 2 — бесконтактная, 0 — нет
uint8_t inv_grenade(uint16_t item) __banked
{
	rtab_t t;
	if (!rtab_open(RES_RULE_ITEMS, &t) || item >= t.n) return 0;
	uint8_t bt = (uint8_t)rtab_word(&t, item, offsetof(r_items_t, battle_type));
	return bt == BT_GRENADE ? 1 : bt == BT_PROXIMITYGRENADE ? 2 : 0;
}

// BattlescapeState::btnInventoryClick (BattlescapeState.cpp:926): playableUnitSelected() && hasInventory()
// — юнит игрока (свой и захваченный разумом), не выбывший, броня с инвентарём (Armor::hasInventory,
// allowInv); InventoryState листает такие же (selectNextPlayerUnit(checkInventory), BattleUnit.cpp:2942)
uint8_t inv_has(uint8_t unit) __banked
{
	unit_t u;
	rtab_t t;
	far_read(UNITS_FAR + (uint16_t)unit * sizeof u, &u, sizeof u);
	if (!u.alive || u.faction != FACTION_PLAYER) return 0;
	if (!rtab_open(RES_RULE_ARMORS, &t) || u.armor_rule >= t.n) return u.type == 0xFFFF;   // без брони — боец
	return (rtab_word(&t, u.armor_rule, offsetof(r_armors_t, flags)) & ARMORS_F_ALLOW_INV) != 0;
}

// Имя юнита (BattleUnit::getName, BattleUnit.cpp:2425): у солдата — его имя, у пришельца — название типа
void inv_unit_name(uint8_t unit, char *buf) __banked
{
	unit_t u;
	rtab_t t;
	soldier_t so;
	buf[0] = 0;
	far_read(UNITS_FAR + (uint16_t)unit * sizeof u, &u, sizeof u);
	if (u.sol != 0xFF) { soldier_get(u.sol, &so); strcpy(buf, so.name); }
	else if (u.type != 0xFFFF && rtab_open(RES_RULE_UNITS, &t) && u.type < t.n) str_copy(rtab_word(&t, u.type, 0), buf, 40);
}

// Клетка как в Inventory::drawGrid: drawRect цветом сетки, внутри — drawRect цветом in (сетка — 0:
// так клетки и стирают прежние предметы). Низ экрана отсекается (у земли последний ряд — неполный)
void inv_cell(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t c, uint8_t in) __banked
{
	int16_t vis = y + h <= 200 ? h : 200 - y;
	if (vis <= 0) return;
	gfx_fill(x, y, w, vis, c);
	int16_t ih = h - 2 < vis - 1 ? h - 2 : vis - 1;
	if (w > 2 && ih > 0) gfx_fill(x + 1, y + 1, w - 2, ih, in);
}

// NumberText с обводкой (Interface/NumberText.cpp): цифра 3x5 в клетке 5x7 — углы на 12, стороны на
// 9 светлее… темнее цвета (блок палитры), сама цифра — цвет + 1; цифры через 4 точки. Строка клетки
// — маски слоёв (бит 4 — левая точка) из строк цифры со сдвигами; одна страница экрана на строку
static const uint8_t num_glyph[10][7] = {        // строки 3x5 и по пустой сверху и снизу (сдвиги слоёв)
	{0,7,5,5,5,7,0}, {0,2,6,2,2,7,0}, {0,7,1,7,4,7,0}, {0,7,1,7,1,7,0}, {0,5,5,7,1,1,0},
	{0,7,4,7,1,7,0}, {0,7,4,7,5,7,0}, {0,7,1,1,1,1,0}, {0,7,5,7,5,7,0}, {0,7,5,7,1,7,0},
};

void inv_num(int16_t x, int16_t y, uint8_t v, uint8_t c) __banked
{
	char s[4];
	fmt_num(s, v, 0);
	uint8_t n = (uint8_t)strlen(s);
	if (x < 0 || x + n * 4 + 1 > 320) return;
	uint8_t old = pg_win3();
	for (uint8_t r = 0; r < 7; r++) {
		int16_t py = y + r;
		if (py < 0 || py >= 200) continue;
		uint8_t *p = gfx_map(x, py);
		for (uint8_t i = 0; i < n; i++, p += 4) {
			const uint8_t *g = num_glyph[s[i] - '0'];
			uint8_t g0 = r < 6 ? g[r + 1] : 0, g1 = g[r], g2 = r ? g[r - 1] : 0;   // цифра со сдвигом 0, 1, 2 вниз
			uint8_t dig = g1 << 1;
			uint8_t side = (g1 << 2) | g1 | (g0 << 1) | (g2 << 1);
			uint8_t corner = (g0 << 2) | g0 | (g2 << 2) | g2;
			for (uint8_t k = 0, b = 16; k < 5; k++, b >>= 1)
				if (dig & b) p[k] = c + 1;
				else if (side & b) p[k] = c + 9;
				else if (corner & b) p[k] = c + 12;
		}
	}
	pg_map3(old);
}

// WarningMessage: плашка 224x24 в (48, 176) цветом battlescape.warning.color2, текст — color
void inv_warn_draw(uint16_t str) __banked
{
	tbox_t b;
	char s[48];
	gfx_fill(48, 176, 224, 24, ui_color_in(UI_SCR_BATTLESCAPE, UI_EL_WARNING, 1));
	str_copy(str, s, sizeof s);
	b.x = 48; b.y = 176 + 8; b.w = 224; b.h = 9; b.font = FNT_SMALL; b.flags = TX_CENTER | TX_CONTRAST;   // WarningMessage.cpp:38
	b.color = b.color2 = ui_color_in(UI_SCR_BATTLESCAPE, UI_EL_WARNING, 0);
	uint8_t old3 = pg_win3();
	text_draw(&b, s);
	pg_map3(old3);
}

// Строка имени предмета: исследованы все требования (SavedGame::isResearched) — его имя, иначе
// «артефакт пришельцев» (#FFFF — нет предмета)
uint16_t inv_item_str(uint16_t item) __banked
{
	rtab_t t;
	r_items_t it;
	uint16_t v[8];
	rtab_open(RES_RULE_ITEMS, &t);
	if (item >= t.n) return 0xFFFF;
	rtab_get(&t, item, &it);
	uint8_t n = it.requires.n > 8 ? 8 : it.requires.n;
	if (n) rtab_tail(&t, it.requires.off, v, n * 2);
	for (uint8_t i = 0; i < n; i++)
		if (v[i] >= RES_BITS * 8 || !((ST->discovered[v[i] >> 3] >> (v[i] & 7)) & 1)) return STR_ALIEN_ARTIFACT;
	return it.name;
}

// Совместима ли обойма с оружием (items.compatibleAmmo)
uint8_t inv_ammo_fits(uint16_t weapon, uint16_t ammo) __banked
{
	rtab_t t;
	rlist_t l;
	uint16_t v[8];
	rtab_open(RES_RULE_ITEMS, &t);
	far_read(t.base + 8 + (uint32_t)weapon * t.size + offsetof(r_items_t, compatible_ammo), &l, sizeof l);
	uint8_t n = l.n > 8 ? 8 : l.n;
	if (!n) return 0;
	rtab_tail(&t, l.off, v, n * 2);
	for (uint8_t i = 0; i < n; i++) if (v[i] == ammo) return 1;
	return 0;
}

// Первая обойма к оружию (compatibleAmmo[0]) — подсказка «чем заряжать»; #FFFF — обойма не нужна
uint16_t inv_ammo_first(uint16_t weapon) __banked
{
	rtab_t t;
	rlist_t l;
	uint16_t v = 0xFFFF;
	rtab_open(RES_RULE_ITEMS, &t);
	if (weapon >= t.n) return v;
	far_read(t.base + 8 + (uint32_t)weapon * t.size + offsetof(r_items_t, compatible_ammo), &l, sizeof l);
	if (l.n) rtab_tail(&t, l.off, &v, 2);
	return v;
}

// Патронов в обойме (clipSize; -1 — бесконечно)
uint16_t inv_clip(uint16_t item) __banked
{
	rtab_t t;
	rtab_open(RES_RULE_ITEMS, &t);
	int16_t c = (int16_t)rtab_word(&t, item, offsetof(r_items_t, clip_size));
	return c < 0 ? 999 : (uint16_t)c;
}

// Предмет — в груз корабля ctx.craft (к своему виду или в свободную строку)
void inv_cargo_add(uint8_t item) __banked
{
	craft_t *cr = &ST->craft[ctx.craft];
	if (cr->cargo == NONE8) return;
	for (uint8_t i = 0; i < CARGO_ITEMS; i++)
		if (ST->cargo[cr->cargo].it[i].item == item) { ST->cargo[cr->cargo].it[i].qty++; return; }
	for (uint8_t i = 0; i < CARGO_ITEMS; i++)
		if (ST->cargo[cr->cargo].it[i].item == NONE8) {
			ST->cargo[cr->cargo].it[i].item = item;
			ST->cargo[cr->cargo].it[i].qty = 1;
			return;
		}
}

// Инвентарь в бою закрыт: руки всех юнитов (слоты кадров сквозные — bitems.c), кадры пуль и пол, вид;
// unit — юнит инвентаря (#FF — перед боем): сменили бойца — он выбран, камера на нём (btnNextClick ->
// BattlescapeState::selectNextPlayerUnit; без смены камера стоит)
extern uint8_t sel;                      // выбранный в бою (scr_battle.c, Win1)
void inv_close_bat(uint8_t page, uint8_t n, uint8_t unit) __banked
{
	bi_hands(page, n);
	fx_build(page, n);
	bv_sync(n);
	uint8_t s = sel;                     // копия (SDCC 4.5)
	if (unit == 0xFF || unit == s) return;
	uint8_t xy[2];
	far_read(UNITS_FAR + (uint16_t)unit * sizeof(unit_t), xy, 2);
	sel = unit;
	bv_center(xy[0], xy[1]);
}
