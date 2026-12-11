// Экран инвентаря бойца (InventoryState OpenXcom, REF/OpenXcom/src/Battlescape/InventoryState.cpp):
// кукла в броне, предметы по секциям (правила invs: руки, пояс, рюкзак, плечи, ноги) и «земля» —
// груз корабля. Рисуется поверх фона TAC01.SCR палитрой боя; спрайты предметов — BIGOBS.PCK
// (32x48 = 2x3 клетки по 16). Записи инвентаря — общий пул в состоянии (state.h, inv_t).
//
// Перекладывание — как Inventory::mouseClick: первый клик берёт предмет (он идёт за курсором),
// второй кладёт; правая кнопка возвращает взятый на место, «unload» разряжает взятое оружие
// (обойма — в левую руку, оружие — в правую). Экран открывается из снаряжения корабля
// («Inventory»), поэтому боец берётся из экипажа: стрелки листают экипаж.
//
// В бою (inv_battle перед открытием; InventoryState(tu = true)) — тот же экран над предметами боя
// (bitem_t, рабочая страница боя): «земля» — предметы на клетке бойца (одинаковые — стопкой),
// время бойца вместо веса, перекладывание стоит времени (RuleInventory::getCost: из секции, откуда
// взят, в секцию, куда кладут; зарядить — 15, разрядить — 8, Inventory.cpp:587-850), не хватает —
// предупреждение (WarningMessage 224x24 в (48, 176), цвета battlescape.warning). Листаются живые
// бойцы отряда, кукла — по броне юнита. После закрытия бою — руки, кадры и пол заново.
//
// Гранаты (бой): взведённая помечена мигающим значком (Inventory::drawPrimers), на земле не ложится
// в стопку (canBeStacked); правая кнопка по гранате перед боем (InventoryState(tu = false)) — окно
// таймера PrimeGrenadeState(inInventoryView) поверх инвентаря или снятие взвода, бесконтактная —
// сразу таймер 0 (Inventory.cpp:737-786, даром: в оригинале только без цены во времени); в бою с
// ценой во времени правая кнопка без предмета в руке закрывает инвентарь. Листаются юниты игрока
// с инвентарём — и захваченные разумом пришельцы (InventoryState::btnNextClick, inv_has).
//
// Перерисовка частичная: клик перерисовывает только затронутые секции (part), несомый предмет
// ходит за курсором поверх экрана — точки под ним сохраняются и возвращаются (carry_io). Полный
// вывод (кукла, подписи секций) — только при открытии и смене бойца: он идёт ~20 кадров.
// Вспомогательное (числа стопок, клетки, плашка, имена, значок гранаты) — scr_inv2.c, банк 10.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "ui.h"
#include "text.h"
#include "gfx.h"
#include "state.h"
#include "game.h"
#include "scrdef.h"
#include "input.h"
#include "far.h"
#include "pages.h"
#include "../../battlescape/loader.h"
#include "../../battlescape/units.h"
#include "../../battlescape/bitems.h"
#include "../../battlescape/bfx.h"
#include "../../battlescape/bview.h"
#include "../../battlescape/bgren.h"
#include "str_ids.h"
#include "scr_inv2.h"
#include "sfx.h"

extern volatile uint16_t frames;         // crt0.s

#define SLOT_W    16
#define SLOT_H    16
#define HAND_W    2
#define HAND_H    3
#define INV_GROUND  0                // порядок записей invs: земля первой (inventories.rul)
#define GL_COLS     64               // столбцов земли за всеми страницами (типов груза — до CARGO_ITEMS)
#define AMMO_X      272              // картинка обоймы под курсором (_selAmmo, InventoryState.cpp:99)
#define AMMO_Y      88
#define SEC_MAX     12               // секций invs (у UFO и TFTD — по 9)
#define SV_MAX      32               // предметов у бойца (клеток во всех секциях меньше)
#define P_SEC(i)    (1u << (i))      // part: перерисовать секцию i
#define P_ALL       0x0FFF
#define P_LABELS    0x4000           // part: и подписи секций
#define P_CARRY     0x8000           // part: только несомый предмет
// Окно таймера PrimeGrenadeState: фон 192x93 в (65, 45), рамка 192x27 в (65, 37) — прямоугольник
// под ним (x и ширина чётные — DMA копирует словами)
#define PR_X 64
#define PR_Y 37
#define PR_W 194
#define PR_H 101

typedef struct {                     // предмет бойца: копия записи пула
	uint16_t rec;
	inv_t v;
	uint8_t w, h;                    // размер в клетках
} sv_t;

// Память банка за кодом (build.ps1: ram банка 27 — с #B700, страница #EF)
static r_invs_t __at(0xB700) secs[SEC_MAX];          // правила секций (читаются при открытии), до #B7A8
static sv_t __at(0xB800) sv[SV_MAX];                 // предметы бойца, до #B9C0
static uint8_t __at(0xB9C0) gl_wh[CARGO_ITEMS];      // размер вида груза на земле: w | h << 4
static uint8_t __at(0xBA00) carry_buf[HAND_W * SLOT_W * HAND_H * SLOT_H];   // точки под несомым, до #C000
// Земля как список видов (груз корабля или предметы на клетке бойца): предмет и сколько их
static uint16_t __at(0xB7A8) gtype[CARGO_ITEMS];     // до #B7E8
static uint8_t __at(0xB9E0) gqty[CARGO_ITEMS];       // до #BA00
// Режим боя (inv_battle): рабочая страница, юнитов всего, бойцов, выбранный, предупреждение
static uint8_t __at(0xB7E8) bm;
static uint8_t __at(0xB7E9) bm_page;
static uint8_t __at(0xB7EA) bm_n;
static uint8_t __at(0xB7EB) bm_ns;
static uint8_t __at(0xB7EC) bm_u;
static uint16_t __at(0xB7ED) bm_warn;    // строка предупреждения (NONE16 — нет)
static uint8_t __at(0xB7EF) bm_wt;       // кадров до его исчезновения
static uint8_t __at(0xB7F0) bm_tu;       // 1 — ходы стоят времени (InventoryState(tu = true)), 0 — перед боем
// Гранаты: окно таймера открыто (PrimeGrenadeState поверх) и для какой записи; пульсация значка
// (Inventory::_animFrame, шаг раз в 125 мс = 6.25 кадра: pr_q — четверти кадра); взведённые среди
// предметов бойца (бит k — sv[k]) и среди видов на земле (бит i — gtype[i])
static uint8_t __at(0xB7F1) pr_win;
static uint16_t __at(0xB7F2) pr_rec;
static uint8_t __at(0xB7F4) pr_fr;
static uint8_t __at(0xB7F5) pr_tm;
static uint8_t __at(0xB7F6) pr_q;
static uint8_t __at(0xB7F7) sv_pr[SV_MAX / 8];
static uint8_t __at(0xB7FB) g_pr[CARGO_ITEMS / 8];   // до #B7FF
#define BIT(a, i)     ((a)[(i) >> 3] & (uint8_t)(1 << ((i) & 7)))
#define BIT_SET(a, i) ((a)[(i) >> 3] |= (uint8_t)(1 << ((i) & 7)))

static char t1[40], t2[8];
static uint16_t hover_item;          // предмет под курсором (подпись внизу)
static uint16_t hover_ammo;          // его обойма (оружие бойца) — картинка и «патронов осталось»
static uint8_t hover_rounds;
static uint8_t sel_sol;              // боец: запись в state (soldier_nth по экипажу)
static uint8_t crew_i;               // его номер в экипаже корабля
static uint8_t nsec, nsv;
static uint8_t c_grid, c_slots, c_num;   // цвета элементов inventory (interfaces.rul)
static uint16_t part;                // что перерисовать в EVT_DRAW; 0 — всё (перерисовка от ui)
static uint16_t carry;               // взятая запись инвентаря (INV_NONE — ничего)
static uint16_t carry_item;          // её предмет и размер — для вывода у курсора
static uint8_t carry_w, carry_h;
static uint8_t carry_on;             // 1 — несомый на экране, точки под ним в carry_buf
static int16_t carry_x, carry_y;     // курсор, у которого он нарисован
static int16_t carry_sx, carry_sy;   // его кадр 32x48 на экране
static uint8_t ground_x;             // прокрутка «земли»: первый показанный столбец
// Земля (Inventory::arrangeGround): клетка каждого вида груза, размеры земли в клетках
static uint8_t gl_x[CARGO_ITEMS], gl_y[CARGO_ITEMS];   // #FF — не лёг (пусто)
static uint8_t gl_sx, gl_sy, gl_xmax;

static const wdef_t w_inv[] = {
	IMG(0, 0, 320, 200, RES_TAC01_SCR),
	CUSR(0, 0, 320, 200, DYN(9), A_CUSTOM, 1),     // кукла, предметы, земля (рисует экран)
	// Цвета — элементы inventory в interfaces.rul (у UFO и TFTD свои); вес — явный: {ALT}-часть
	// золотая или красная при перегрузе (InventoryState::updateStats)
	TXT(28, 6, 210, 17, UI_EL_TEXTNAME, DYN(0), BIG),
	TXT(245, 24, 70, 9, EL_RAW + 1, DYN(1), 0),    // вес
	TXT(128, 140, 160, 9, UI_EL_TEXTITEM, DYN(2), 0),   // предмет под курсором
	TXT(245, 32, 50, 9, UI_EL_TEXTFIRING, DYN(3), 0),   // меткость
	TXT(245, 40, 50, 9, UI_EL_TEXTREACTION, DYN(4), 0), // реакции
	TXT(245, 48, 50, 9, UI_EL_TEXTPSISKILL, DYN(5), 0), // пси-навык
	TXT(245, 56, 50, 9, UI_EL_TEXTPSISTRENGTH, DYN(6), 0),   // пси-сила
	TXT(254, 64, 66, 24, UI_EL_TEXTAMMO, DYN(7), 0),    // патронов в оружии под курсором
	HOT(237, 1, 35, 22, A_CUSTOM, 6, ESC),         // OK
	HOT(273, 1, 23, 22, A_CUSTOM, 2, 0),           // предыдущий боец
	HOT(297, 1, 23, 22, A_CUSTOM, 3, 0),           // следующий
	HOT(288, 32, 32, 25, A_CUSTOM, 4, 0),          // разрядить взятое оружие (unload)
	HOT(289, 137, 32, 15, A_CUSTOM, 5, 0),         // следующая страница «земли»
};

static const scr_t tab[] = {
	SCR(SCR_INVENTORY, UI_SCR_INVENTORY, RES_PAL_BATTLESCAPE, RES_TAC01_SCR, SF_RAWPAL | SF_CONTRAST, w_inv),   // тексты — setHighContrast (InventoryState.cpp:142-159)
};

static uint8_t item_big(uint16_t item, int16_t *w, int16_t *h)
{
	rtab_t t;
	r_items_t it;
	rtab_open(RES_RULE_ITEMS, &t);
	if (item >= t.n) return 0;
	rtab_get(&t, item, &it);
	*w = it.inv_width ? it.inv_width : 1;
	*h = it.inv_height ? it.inv_height : 1;
	return it.big_sprite >= 0 ? (uint8_t)it.big_sprite : 0xFF;
}

// --- правила секций и предметы бойца

static void secs_load(void)
{
	rtab_t t;
	rtab_open(RES_RULE_INVS, &t);
	nsec = t.n > SEC_MAX ? SEC_MAX : (uint8_t)t.n;
	for (uint8_t i = 0; i < nsec; i++) rtab_get(&t, i, &secs[i]);
}

static uint8_t sec_named(uint16_t name)
{
	for (uint8_t i = 0; i < nsec; i++) if (secs[i].name == name) return i;
	return 0xFF;
}

// --- данные: записи (кампания — пул inv_t, бой — bitem_t; боец — номер юнита) и земля

static far_t bi_far(uint16_t r)
{
	return FAR(bm_page + 1, TL_BITEMS) + r * sizeof(bitem_t);
}

static void rec_get(uint16_t r, inv_t *v)
{
	bitem_t b;
	if (!bm) { inv_get(r, v); return; }
	far_read(bi_far(r), &b, sizeof b);
	v->soldier = b.owner == BI_NONE || b.owner == BI_GROUND ? NONE8 : b.owner;
	v->slot = b.slot; v->x = b.x; v->y = b.y;
	v->item = b.item; v->ammo = b.ammo; v->rounds = b.rounds;
}

static void rec_put(uint16_t r, const inv_t *v)
{
	bitem_t b;
	if (!bm) { inv_put(r, v); return; }
	far_read(bi_far(r), &b, sizeof b);
	b.owner = v->soldier == NONE8 ? BI_NONE : v->soldier;
	b.slot = v->slot; b.x = v->x; b.y = v->y;
	b.item = v->item; b.ammo = v->ammo; b.rounds = v->rounds > 255 ? 255 : (uint8_t)v->rounds;
	far_write(bi_far(r), &b, sizeof b);
}

static uint16_t rec_alloc(void)
{
	bitem_t b;
	if (!bm) return inv_alloc();
	for (uint16_t i = 0; i < BI_MAX; i++) {
		far_read(bi_far(i), &b, 1);
		if (b.owner == BI_NONE) { bi_used((uint8_t)(i + 1)); return i; }
	}
	return INV_NONE;
}

static void unit_get(unit_t *u)
{
	far_read(UNITS_FAR + (uint16_t)bm_u * sizeof *u, u, sizeof *u);
}

// Клетка «земли» бойца: его клетка, а перед боем — клетка груза корабля (клетка первого бойца, bitems.c):
// там OpenXcom ставит всех бойцов на время раскладки (BattlescapeGenerator.cpp:709-717) — кучу видит каждый
static void ground_get(unit_t *u)
{
	unit_get(u);
	if (bm && !bm_tu) far_read(UNITS_FAR, u, 3);   // x, y, z бойца 0
}

// Предмет на клетке бойца (owner BI_GROUND): 1 — да
static uint8_t on_tile(const bitem_t *b, const unit_t *u)
{
	return b->owner == BI_GROUND && b->x == u->x && b->y == u->y && b->z == u->z;
}

// Взведённая граната (BattleItem::getFuseTimer() >= 0: в rounds — таймер + 1); вне боя таймеров нет
static uint8_t primed(uint16_t item, uint8_t rounds)
{
	return bm && rounds && inv_grenade(item);
}

// Копия записей бойца: по ней рисуются секции и ищется предмет под курсором (пул — до 1024
// записей, перебирать его каждый кадр дорого). Перечитывается после каждого изменения
static void sol_load(void)
{
	inv_t v;
	int16_t w, h;
	nsv = 0;
	memset(sv_pr, 0, sizeof sv_pr);
	if (sel_sol == NONE8) return;
	uint16_t n = bm ? BI_MAX : ST->ninv;
	for (uint16_t i = 0; i < n && nsv < SV_MAX; i++) {
		rec_get(i, &v);
		if (v.soldier != sel_sol || v.slot >= nsec) continue;
		if (primed(v.item, (uint8_t)v.rounds)) BIT_SET(sv_pr, nsv);
		sv_t *s = &sv[nsv++];
		item_big(v.item, &w, &h);
		s->rec = i;
		s->v = v;
		s->w = (uint8_t)w;
		s->h = (uint8_t)h;
	}
}

// Предмет бойца в клетке секции (номер в sv или #FF); взятый не считается — его место свободно
static uint8_t item_at(uint8_t slot, uint8_t x, uint8_t y)
{
	for (uint8_t k = 0; k < nsv; k++) {
		const sv_t *s = &sv[k];
		if (s->v.slot != slot || s->rec == carry) continue;
		if (secs[slot].type == 1 || (x >= s->v.x && x < s->v.x + s->w && y >= s->v.y && y < s->v.y + s->h))
			return k;
	}
	return 0xFF;
}

// Ляжет ли взятый предмет в секцию с клетки (x, y) (RuleInventory::fitItemInSlot и overlapItems):
// в руку — если она пуста; в сетку — все его клетки есть в маске и свободны
static uint8_t fits(uint8_t slot, uint8_t x, uint8_t y)
{
	const r_invs_t *r = &secs[slot];
	if (r->type == 1) return item_at(slot, 0, 0) == 0xFF;
	for (uint8_t j = 0; j < carry_h; j++)
		for (uint8_t i = 0; i < carry_w; i++) {
			uint8_t cx = x + i, cy = y + j;
			if (cx >= r->cols || cy >= r->rows || !(r->mask & (1u << (cy * 4 + cx)))) return 0;
			if (item_at(slot, cx, cy) != 0xFF) return 0;
		}
	return 1;
}

// Секция и клетка под точкой экрана (RuleInventory::checkSlotInPosition): рука — вся рамка 2x3,
// земля — до края экрана, сетка — только клетки маски; #FF — мимо
static uint8_t hit_slot(int16_t px, int16_t py, uint8_t *cx, uint8_t *cy)
{
	for (uint8_t i = 0; i < nsec; i++) {
		const r_invs_t *r = &secs[i];
		int16_t dx = px - (int16_t)r->x, dy = py - (int16_t)r->y;
		if (dx < 0 || dy < 0) continue;
		uint8_t x = (uint8_t)((uint16_t)dx / SLOT_W), y = (uint8_t)((uint16_t)dy / SLOT_H);
		if (r->type == 1) {
			if (dx >= HAND_W * SLOT_W || dy >= HAND_H * SLOT_H) continue;
			x = y = 0;
		} else if (r->type == 2) {
			if (px >= 320 || py >= 200) continue;
		} else if (x >= r->cols || y >= r->rows || !(r->mask & (1u << (y * 4 + x)))) continue;
		*cx = x;
		*cy = y;
		return i;
	}
	return 0xFF;
}

// --- сетка

// Клетка как в Inventory::drawGrid (scr_inv2.c)
#define grid_cell inv_cell

// Сетка секций из m; labels — и подписи над ними (только при полном выводе: клетки их не задевают)
static void draw_grid(uint16_t m, uint8_t labels)
{
	tbox_t b;
	b.w = 80; b.h = 9; b.font = FNT_SMALL; b.flags = TX_CONTRAST;
	b.color = b.color2 = c_slots;
	for (uint8_t i = 0; i < nsec; i++) {
		if (!(m & P_SEC(i))) continue;
		const r_invs_t *r = &secs[i];
		if (r->type == 1) {                      // рука: одна рамка 2x3 клетки
			grid_cell((int16_t)r->x, (int16_t)r->y, HAND_W * SLOT_W, HAND_H * SLOT_H, c_grid, 0);
		} else if (r->type == 2) {               // земля: клетки до края и до низа экрана — те же
			int16_t gx = (int16_t)r->x, gy = (int16_t)r->y;   // рамки линиями по чёрному полю
			gfx_fill(gx, gy, 320 - gx, 200 - gy, 0);
			for (int16_t y = gy; y < 200; y += SLOT_H) gfx_fill(gx, y, 320 - gx, 1, c_grid);
			for (int16_t x = gx; x < 320; x += SLOT_W) gfx_fill(x, gy, 1, 200 - gy, c_grid);
		} else {                                 // сетка: клетки по маске
			for (uint8_t y = 0; y < r->rows; y++)
				for (uint8_t x = 0; x < r->cols; x++)
					if (r->mask & (1u << (y * 4 + x)))
						grid_cell((int16_t)r->x + x * SLOT_W, (int16_t)r->y + y * SLOT_H,
							  SLOT_W + 1, SLOT_H + 1, c_grid, 0);
		}
		if (!labels) continue;
		// Подпись секции над ней (высота мелкого шрифта с интервалом), высокий контраст
		b.x = (int16_t)r->x;
		b.y = (int16_t)r->y - font_height(FNT_SMALL);
		uint8_t old3 = pg_win3();                // вывод текста оставляет в Win3 страницу экрана, а ST — там
		text_draw(&b, str_get(r->name));
		pg_map3(old3);
	}
}

// --- земля: груз корабля (Inventory::arrangeGround)

// Виды груза в порядке std::map по id предмета (ItemContainer оригинала — так они и ложатся на
// землю), каждый — в самую левую верхнюю клетку, где он помещается: сверху вниз, потом вправо, не
// переходя границу страницы земли. Одинаковые предметы — стопкой в одной клетке.
// Виды на земле: груз корабля, в бою — предметы на клетке бойца (одинаковые — стопкой)
static void ground_build(void)
{
	memset(gtype, 0xFF, sizeof gtype);
	memset(gqty, 0, sizeof gqty);
	memset(g_pr, 0, sizeof g_pr);
	if (!bm) {
		craft_t *cr = &ST->craft[ctx.craft];
		if (cr->cargo == NONE8) return;
		for (uint8_t i = 0; i < CARGO_ITEMS; i++) {
			uint8_t it = ST->cargo[cr->cargo].it[i].item;
			if (it == NONE8 || !ST->cargo[cr->cargo].it[i].qty) continue;
			gtype[i] = it;
			gqty[i] = ST->cargo[cr->cargo].it[i].qty;
		}
		return;
	}
	unit_t u;
	bitem_t b;
	ground_get(&u);
	for (uint16_t i = 0; i < BI_MAX; i++) {
		far_read(bi_far(i), &b, sizeof b);
		if (!on_tile(&b, &u)) continue;
		// взведённая граната в стопку не ложится (Inventory::canBeStacked, Inventory.cpp:1005)
		uint8_t p = primed(b.item, b.rounds), k = 0;
		while (k < CARGO_ITEMS && gtype[k] != 0xFFFF && (p || BIT(g_pr, k) || gtype[k] != b.item)) k++;
		if (k == CARGO_ITEMS) continue;
		gtype[k] = b.item;
		gqty[k]++;
		if (p) BIT_SET(g_pr, k);
	}
}

// Запись предмета вида ci на клетке бойца (INV_NONE — нет): взведённый вид — одна граната, k-я
// взведённая такого предмета на клетке (виды строятся по порядку записей; взятый вид — qty 0)
static uint16_t ground_rec(uint8_t ci)
{
	unit_t u;
	bitem_t b;
	uint16_t it = gtype[ci];
	uint8_t p = BIT(g_pr, ci) ? 1 : 0, k = 0;
	if (p)
		for (uint8_t j = 0; j < ci; j++)
			if (gtype[j] == it && gqty[j] && BIT(g_pr, j)) k++;
	ground_get(&u);
	for (uint16_t i = 0; i < BI_MAX; i++) {
		far_read(bi_far(i), &b, sizeof b);
		if (!on_tile(&b, &u) || b.item != it || primed(b.item, b.rounds) != p) continue;
		if (!k) return i;
		k--;
	}
	return INV_NONE;
}

static void ground_arrange(void)
{
	rtab_t t;
	uint8_t ord[CARGO_ITEMS], n = 0, occ[GL_COLS];
	const r_invs_t *r = &secs[INV_GROUND];
	gl_sx = (uint8_t)((320 - (int16_t)r->x) / SLOT_W);
	gl_sy = (uint8_t)((200 - (int16_t)r->y) / SLOT_H);
	gl_xmax = 0;
	memset(gl_x, 0xFF, sizeof gl_x);
	memset(occ, 0, sizeof occ);
	ground_build();
	if (!gl_sx || !gl_sy) return;
	rtab_open(RES_RULE_ITEMS, &t);
	for (uint8_t i = 0; i < CARGO_ITEMS; i++) {  // вставкой по месту id
		if (gtype[i] == 0xFFFF || !gqty[i]) continue;
		uint16_t rk = rtab_word(&t, gtype[i], offsetof(r_items_t, sort_rank));
		uint8_t k = n++;
		while (k && rtab_word(&t, gtype[ord[k - 1]], offsetof(r_items_t, sort_rank)) > rk) {
			ord[k] = ord[k - 1];
			k--;
		}
		ord[k] = i;
	}
	for (uint8_t j = 0; j < n; j++) {
		uint8_t ci = ord[j];
		int16_t w, h;
		item_big(gtype[ci], &w, &h);
		gl_wh[ci] = (uint8_t)(w | (h << 4));
		if (w > gl_sx || h > gl_sy) continue;
		uint8_t x = 0, y = 0, rows = (uint8_t)(((1u << h) - 1) & 0xFF);
		for (;;) {
			uint8_t ok = x + w <= GL_COLS && (x % gl_sx) + w <= gl_sx;   // не через границу страницы
			for (uint8_t d = 0; ok && d < (uint8_t)w; d++) ok = !(occ[x + d] & (rows << y));
			if (ok) break;
			if (++y > gl_sy - h) { y = 0; if (++x >= GL_COLS) break; }
		}
		if (x >= GL_COLS) continue;
		for (uint8_t d = 0; d < (uint8_t)w; d++) occ[x + d] |= (uint8_t)(rows << y);
		gl_x[ci] = x;
		gl_y[ci] = y;
		if (x + w > gl_xmax) gl_xmax = (uint8_t)(x + w);
	}
}

// Вид груза в клетке земли (cx, cy — клетка на экране; прокрутка учтена); NONE8 — пусто.
// Взятый последний из стопки оставляет пустое место до следующей раскладки — как в оригинале
static uint16_t ground_item(uint8_t cx, uint8_t cy, uint8_t *slot_out)
{
	uint8_t col = cx + ground_x;
	for (uint8_t i = 0; i < CARGO_ITEMS; i++) {
		uint8_t gx = gl_x[i], gy = gl_y[i];
		uint16_t it = gtype[i];
		if (gx == 0xFF || it == 0xFFFF || !gqty[i]) continue;
		if (col < gx || col >= gx + (gl_wh[i] & 15) || cy < gy || cy >= gy + (gl_wh[i] >> 4)) continue;
		if (slot_out) *slot_out = i;
		return it;
	}
	return NONE16;
}

// --- вывод

// Спрайт предмета в клетке секции (кадр BIGOBS — 32x48, рисуется как есть)
static void draw_item(uint16_t item, int16_t x, int16_t y)
{
	int16_t w, h;
	uint8_t sp = item_big(item, &w, &h);
	if (sp == 0xFF) return;
	gfx_sprite(RES_BIGOBS_PCK, sp, x, y);
}

// Броня бойца (правило armors; #FFFF — нет) и его сила
static uint16_t sol_armor(uint8_t *str)
{
	soldier_t so;
	if (bm) {
		unit_t u;
		unit_get(&u);
		*str = u.strength;
		return u.armor_rule;
	}
	soldier_get(sel_sol, &so);
	*str = so.cur.strength;
	return so.armor == NONE8 ? 0xFFFF : so.armor;
}

// Кукла (прямоугольник экрана: целиком — при полном выводе, кусок — под закрытым окном таймера)
static void draw_soldier(int16_t x, int16_t y, int16_t w, int16_t h)
{
	rtab_t t;
	r_armors_t ar;
	uint8_t str;
	if (sel_sol == NONE8) return;           // экипажа нет: soldier_get(255) прочёл бы чужое
	uint16_t a = sol_armor(&str);
	rtab_open(RES_RULE_ARMORS, &t);
	if (a >= t.n) return;
	rtab_get(&t, a, &ar);
	if (!ar.inv_image) return;
	gfx_key = 1;                                 // кукла — картинка 320x200 с прозрачным фоном
	gfx_blit(ar.inv_image, x, y, x, y, w, h);
	gfx_key = 0;
}

// Угол спрайта предмета бойца k на экране (Inventory::drawItems): в руке — по центру рамки 2x3
static void sv_pos(uint8_t k, int16_t *px, int16_t *py)
{
	const sv_t *s = &sv[k];
	const r_invs_t *r = &secs[s->v.slot];
	int16_t x = (int16_t)r->x + s->v.x * SLOT_W, y = (int16_t)r->y + s->v.y * SLOT_H;
	if (r->type == 1) {
		x += (HAND_W - s->w) * SLOT_W / 2;
		y += (HAND_H - s->h) * SLOT_H / 2;
	}
	*px = x;
	*py = y;
}

// Угол вида i на земле (0 — не на этой странице земли или пусто)
static uint8_t gl_pos(uint8_t i, int16_t *px, int16_t *py)
{
	uint8_t gx = gl_x[i];
	if (gx == 0xFF || gtype[i] == 0xFFFF || !gqty[i] || gx < ground_x || gx - ground_x >= gl_sx) return 0;
	*px = (int16_t)secs[INV_GROUND].x + (int16_t)(gx - ground_x) * SLOT_W;
	*py = (int16_t)secs[INV_GROUND].y + (int16_t)gl_y[i] * SLOT_H;
	return 1;
}

// Предметы бойца в секциях из m и груз корабля на «земле» (Inventory::drawItems): в руке предмет —
// по центру рамки 2x3; на земле — по раскладке, у стопки поверх всех предметов её число (numStack)
static void draw_items(uint16_t m)
{
	int16_t x, y;
	for (uint8_t k = 0; k < nsv; k++) {
		const sv_t *s = &sv[k];
		if (s->rec == carry || !(m & P_SEC(s->v.slot)) || secs[s->v.slot].type == 2) continue;
		sv_pos(k, &x, &y);
		draw_item(s->v.item, x, y);
	}
	if (!(m & P_SEC(INV_GROUND))) return;
	for (uint8_t pass = 0; pass < 2; pass++)
		for (uint8_t i = 0; i < CARGO_ITEMS; i++) {
			uint8_t q = gqty[i];
			if (!gl_pos(i, &x, &y)) continue;
			if (!pass) { draw_item(gtype[i], x, y); continue; }
			if (q < 2) continue;
			inv_num(x + (gl_wh[i] & 15) * SLOT_W - (q > 9 ? 8 : 4), y + (gl_wh[i] >> 4) * SLOT_H - 6, q, c_num);
		}
}

// Значки взведённых гранат (Inventory::drawPrimers, Inventory.cpp:1027): у предметов бойца (кроме
// взятого) и на земле — в углу спрайта; шаг пульсации — pr_fr
static void draw_primers(void)
{
	int16_t x, y;
	for (uint8_t k = 0; k < nsv; k++) {
		if (!BIT(sv_pr, k) || sv[k].rec == carry || secs[sv[k].v.slot].type == 2) continue;
		sv_pos(k, &x, &y);
		inv_primer(x, y, pr_fr);
	}
	for (uint8_t i = 0; i < CARGO_ITEMS; i++)            // плашка предупреждения (48, 176) — поверх них
		if (BIT(g_pr, i) && gl_pos(i, &x, &y) && !(bm_wt && y > 172 && x > 44 && x < 272)) inv_primer(x, y, pr_fr);
}

// Обойма оружия под курсором (InventoryState::invMouseOver): рамка 2x3 клетки цветом сетки, внутри
// цвет 15, обойма по центру; нет — место пустое (там фон TAC01 чёрный)
static void draw_ammo(void)
{
	if (hover_ammo == NONE16) { gfx_fill(AMMO_X, AMMO_Y, HAND_W * SLOT_W, HAND_H * SLOT_H, 0); return; }
	int16_t w, h;
	grid_cell(AMMO_X, AMMO_Y, HAND_W * SLOT_W, HAND_H * SLOT_H, c_grid, 15);
	item_big(hover_ammo, &w, &h);
	draw_item(hover_ammo, AMMO_X + (HAND_W - w) * SLOT_W / 2, AMMO_Y + (HAND_H - h) * SLOT_H / 2);
}

// --- несомый предмет: рисуется поверх всего по центру рамки 2x3 у курсора (Inventory::_selection,
// RuleItem::drawHandSprite); точки под ним — в памяти банка, перед изменениями экрана они
// возвращаются: иначе предмет оставлял след на кукле, сетке и надписях

static void carry_io(uint8_t save)
{
	uint8_t old = pg_win3(), *b = carry_buf;
	for (int16_t r = 0; r < HAND_H * SLOT_H; r++, b += HAND_W * SLOT_W) {
		int16_t y = carry_sy + r, x0 = carry_sx, n = HAND_W * SLOT_W, o = 0;
		if (y < 0 || y >= 200) continue;
		if (x0 < 0) { o = -x0; n += x0; x0 = 0; }
		if (x0 + n > 320) n = 320 - x0;
		if (n <= 0) continue;
		uint8_t *p = gfx_map(x0, y);
		if (save) memcpy(b + o, p, (uint16_t)n); else memcpy(p, b + o, (uint16_t)n);
	}
	pg_map3(old);
}

static void carry_hide(void)
{
	if (!carry_on) return;
	carry_io(0);
	carry_on = 0;
}

static void carry_show(void)
{
	if (carry == INV_NONE) return;
	carry_x = cursor_x;
	carry_y = cursor_y;
	carry_sx = cursor_x - HAND_W * SLOT_W / 2 + (HAND_W - carry_w) * SLOT_W / 2;
	carry_sy = cursor_y - HAND_H * SLOT_H / 2 + (HAND_H - carry_h) * SLOT_H / 2;
	carry_io(1);
	carry_on = 1;
	draw_item(carry_item, carry_sx, carry_sy);
}

static void carry_set(uint16_t rec, uint16_t item)
{
	int16_t w, h;
	item_big(item, &w, &h);
	carry = rec;
	carry_item = item;
	carry_w = (uint8_t)w;
	carry_h = (uint8_t)h;
}

// --- время и предупреждения (бой)

// WarningMessage (плашка 224x24 в (48, 176), scr_inv2.c), ~1.5 с
#define draw_warn() inv_warn_draw(bm_warn)

static void warn(uint16_t str)
{
	bm_warn = str;
	bm_wt = 75;
	draw_warn();
}

// Цена перекладывания из секции from в секцию to (RuleInventory::getCost; нет в таблице — 0)
static uint8_t move_cost(uint8_t from, uint8_t to)
{
	rtab_t t;
	uint16_t p[2 * SEC_MAX];
	if (from >= nsec) return 0;
	uint8_t n = secs[from].costs.n > 2 * SEC_MAX ? 2 * SEC_MAX : secs[from].costs.n;
	rtab_open(RES_RULE_INVS, &t);
	if (n) rtab_tail(&t, secs[from].costs.off, p, (uint16_t)n * 2);
	for (uint8_t i = 0; i + 1 < n; i += 2) if (p[i] == to) return (uint8_t)p[i + 1];
	return 0;
}

// Списать время бойца (spendTimeUnits): 1 — хватило (вне боя всегда)
static uint8_t tu_spend(uint8_t cost)
{
	unit_t u;
	if (!bm || !bm_tu || !cost) return 1;    // перед боем (после брифинга) — даром
	unit_get(&u);
	if (u.tu < cost) { warn(STR_NOT_ENOUGH_TIME_UNITS); return 0; }
	u.tu -= cost;
	far_write(UNITS_FAR + (uint16_t)bm_u * sizeof u, &u, sizeof u);
	ui_dirty(1);
	return 1;
}

// --- перекладывание: груз корабля («земля») <-> слоты бойца

// Взятый — назад в груз корабля (заряженное оружие — с обоймой); запись освобождается
static void carry_to_ground(inv_t *v)
{
	if (bm) {                                    // в бою — предмет на клетку бойца (с обоймой)
		unit_t u;
		bitem_t b;
		ground_get(&u);
		far_read(bi_far(carry), &b, sizeof b);
		b.owner = BI_GROUND; b.slot = INV_GROUND; b.x = u.x; b.y = u.y; b.z = u.z;
		far_write(bi_far(carry), &b, sizeof b);
	} else {
		inv_cargo_add((uint8_t)v->item);
		if (v->ammo != NONE16) inv_cargo_add((uint8_t)v->ammo);
		v->soldier = NONE8;
		inv_put(carry, v);
	}
	carry = INV_NONE;
	ground_arrange();
	part |= P_SEC(INV_GROUND);
}

// Правая кнопка с предметом в руке: вернуть его на место (взятый с земли — в груз)
static void carry_cancel(void)
{
	inv_t v;
	if (carry == INV_NONE) return;
	rec_get(carry, &v);
	if (v.slot == INV_GROUND) carry_to_ground(&v);
	else { part |= P_SEC(v.slot); carry = INV_NONE; }
	sol_load();
}

// Разрядить взятое оружие (Inventory::unload): обе руки свободны (кроме него самого) — обойма в
// левую руку, оружие в правую. Предупреждения оригинала (WarningMessage) пока не выводятся
static uint8_t unload_weapon(void)
{
	inv_t v;
	if (carry == INV_NONE) return 0;
	rec_get(carry, &v);
	uint8_t rh = sec_named(STR_RIGHT_HAND), lh = sec_named(STR_LEFT_HAND);
	if (v.ammo == NONE16 || rh == 0xFF || lh == 0xFF) return 0;
	for (uint8_t k = 0; k < nsv; k++)
		if (sv[k].rec != carry && secs[sv[k].v.slot].type == 1) { warn(STR_BOTH_HANDS_MUST_BE_EMPTY); return 0; }
	if (!tu_spend(8)) return 0;
	uint16_t rec = rec_alloc();
	if (rec == INV_NONE) return 0;
	inv_t a = { sel_sol, lh, 0, 0, v.ammo, NONE16, v.rounds };
	rec_put(rec, &a);
	v.slot = rh; v.x = v.y = 0;
	v.ammo = NONE16;
	v.rounds = 0;
	rec_put(carry, &v);
	carry = INV_NONE;
	part |= P_SEC(rh) | P_SEC(lh);
	sol_load();
	return 1;
}

// Левый клик (Inventory::mouseClick): взять предмет под курсором или положить взятый — клетка
// берётся под левой верхней клеткой несомого предмета, мимо секций — у земли по курсору
static void click_at(int16_t px, int16_t py)
{
	uint8_t cx, cy, slot, pw;
	if (sel_sol == NONE8) return;                // экипажа нет — записи на «бойца 255» не заводить
	if (carry == INV_NONE) {                     // взять
		slot = hit_slot(px, py, &cx, &cy);
		if (slot == 0xFF) return;
		if (secs[slot].type == 2) {
			uint8_t ci;
			uint16_t it = ground_item(cx, cy, &ci), rec = INV_NONE;
			if (it == NONE16) return;
			if (bm) {                            // в бою — сам предмет с клетки: несёт боец
				bitem_t b;
				rec = ground_rec(ci);
				if (rec == INV_NONE) return;
				far_read(bi_far(rec), &b, sizeof b);
				b.owner = sel_sol; b.slot = INV_GROUND; b.x = b.y = 0;
				far_write(bi_far(rec), &b, sizeof b);
			} else {
				rec = inv_alloc();
				if (rec == INV_NONE) return;
				inv_t v = { sel_sol, slot, 0, 0, it, NONE16, 0 };
				inv_put(rec, &v);
				uint8_t cg = ST->craft[ctx.craft].cargo;
				if (!--ST->cargo[cg].it[ci].qty) ST->cargo[cg].it[ci].item = NONE8;
			}
			gqty[ci]--;
			carry_set(rec, it);
			pw = BIT(g_pr, ci);
		} else {
			uint8_t k = item_at(slot, cx, cy);
			if (k == 0xFF) return;
			carry_set(sv[k].rec, sv[k].v.item);
			pw = BIT(sv_pr, k);
		}
		part |= P_SEC(slot);
		sol_load();
		if (pw) warn(STR_GRENADE_IS_ACTIVATED);   // взята взведённая (Inventory.cpp:608)
		return;
	}
	slot = hit_slot(px - HAND_W * SLOT_W / 2 + (HAND_W - carry_w) * SLOT_W / 2 + SLOT_W / 2,
			py - HAND_H * SLOT_H / 2 + (HAND_H - carry_h) * SLOT_H / 2 + SLOT_H / 2, &cx, &cy);
	if (slot == 0xFF) {
		slot = hit_slot(px, py, &cx, &cy);
		if (slot == 0xFF || secs[slot].type != 2) return;
	}
	inv_t v;
	rec_get(carry, &v);
	if (secs[slot].type == 2) {                  // на землю — в груз корабля (в бою — на клетку)
		if (!tu_spend(move_cost(v.slot, slot))) return;
		sfx_batc(SC_ITEM_DROP);                  // Inventory.cpp:591-726 (звуки раскладки)
		carry_to_ground(&v);
		sol_load();
		return;
	}
	uint8_t k = item_at(slot, cx, cy);
	if (k != 0xFF) {                             // занято: оружие — зарядить взятой обоймой
		inv_t w = sv[k].v;
		rtab_t t;
		rtab_open(RES_RULE_ITEMS, &t);
		far_t ca = t.base + 8 + (uint32_t)w.item * t.size + offsetof(r_items_t, compatible_ammo) + 2;
		if (!far_byte(ca)) return;               // не оружие с обоймой — молча (Inventory.cpp:665)
		if (!inv_ammo_fits(w.item, v.item)) { warn(STR_WRONG_AMMUNITION_FOR_THIS_WEAPON); return; }
		if (w.ammo != NONE16) { warn(STR_WEAPON_IS_ALREADY_LOADED); return; }
		if (!tu_spend(15)) return;
		w.ammo = v.item;
		w.rounds = v.rounds ? v.rounds : inv_clip(v.item);
		rec_put(sv[k].rec, &w);
		v.soldier = NONE8;                       // обойма ушла в оружие
		rec_put(carry, &v);
		sfx_batc(SC_ITEM_RELOAD);
	} else {
		if (!fits(slot, cx, cy)) return;
		if (!tu_spend(move_cost(v.slot, slot))) return;
		v.slot = slot; v.x = cx; v.y = cy;
		rec_put(carry, &v);
		sfx_batc(SC_ITEM_DROP);
	}
	carry = INV_NONE;
	part |= P_SEC(slot);
	sol_load();
}

// --- гранаты: правая кнопка без предмета в руке (Inventory::mouseClick, Inventory.cpp:737-786)

// Окно таймера PrimeGrenadeState(inInventoryView = true) поверх инвентаря (рисует bgren.c, банк 38;
// палитра та же — PAL_BATTLESCAPE, PrimeGrenadeState.cpp:61)
static void pr_draw(void)
{
	uint8_t old3 = pg_win3();                    // текст оставляет в Win3 страницу экрана, а ST — там
	gr_draw();
	pg_map3(old3);
}

// Перед боем (tu = false; на базе — ничего: _base без includePrimeStateInSavedLayout): граната —
// окно таймера, бесконтактная — сразу таймер 0 («граната активирована»), взведённая — снять взвод
// («граната деактивирована»), всё даром. В бою (tu = true) — закрыть инвентарь (Inventory.cpp:783)
static void right_click(int16_t px, int16_t py)
{
	uint8_t cx, cy, ci, slot;
	uint16_t rec;
	bitem_t b;
	if (!bm) return;
	if (bm_tu) { UI_GO(A_POP, 0); return; }
	slot = hit_slot(px, py, &cx, &cy);
	if (slot == 0xFF) return;
	if (secs[slot].type == 2) {                  // getItem(slot, x + _groundOffset, y)
		if (ground_item(cx, cy, &ci) == NONE16) return;
		rec = ground_rec(ci);
	} else {
		uint8_t k = item_at(slot, cx, cy);
		if (k == 0xFF) return;
		rec = sv[k].rec;
	}
	if (rec == INV_NONE) return;
	far_read(bi_far(rec), &b, sizeof b);
	uint8_t g = inv_grenade(b.item);
	if (!g) return;
	if (!b.rounds && g == 1) {                   // PrimeGrenadeState: таймер — кнопкой окна
		pr_win = 1;
		pr_rec = rec;
		pr_draw();
		return;
	}
	warn(b.rounds ? STR_GRENADE_IS_DEACTIVATED : STR_GRENADE_IS_ACTIVATED);
	b.rounds = b.rounds ? 0 : 1;                 // setFuseTimer(-1) / setFuseTimer(0)
	far_write(bi_far(rec), &b, sizeof b);
	ground_arrange();                            // arrangeGround(false): взведённая — из стопки
	sol_load();
	part |= P_SEC(slot) | P_SEC(INV_GROUND);
}

// Окно таймера закрыто: кнопка h — setFuseTimer(h) (PrimeGrenadeState::btnClick), #FF — отмена
// правой кнопкой. Дальше InventoryState::init: земля — с первой страницы (setSelectedUnit:
// _groundOffset 999), всё заново; здесь — фон и кукла под окном, секции с подписями
static void pr_close(uint8_t h)
{
	bitem_t b;
	if (h != 0xFF) {
		far_read(bi_far(pr_rec), &b, sizeof b);
		b.rounds = h + 1;
		far_write(bi_far(pr_rec), &b, sizeof b);
	}
	pr_win = 0;
	gfx_bg(RES_TAC01_SCR, PR_X, PR_Y, PR_W, PR_H);
	draw_soldier(PR_X, PR_Y, PR_W, PR_H);
	ground_x = 0;
	ground_arrange();
	sol_load();
	part |= P_ALL | P_LABELS;
	ui_dirty(7);                                 // «патронов осталось» задевает окно справа
}

// --- экран

void inv_battle(uint8_t page, uint8_t unit, uint8_t nsold, uint8_t n, uint8_t tu) __banked
{
	bm = 1;
	bm_tu = tu;
	bm_page = page;
	bm_u = unit;
	bm_ns = nsold;
	bm_n = n;
}

uint8_t inv_scr_get(uint8_t id, sdef_t *s, wdef_t *w) __banked
{
	return scr_find(tab, sizeof tab / sizeof tab[0], id, s, w);
}

// Вес бойца (BattleUnit::getCarriedWeight): броня, предметы и обоймы в оружии; взятый — не в счёт
static uint16_t sol_weight(void)
{
	rtab_t t;
	uint8_t str;
	uint16_t wt = 0, a = sol_armor(&str);
	rtab_open(RES_RULE_ARMORS, &t);
	if (a < t.n) wt = (uint8_t)rtab_word(&t, a, offsetof(r_armors_t, weight));
	rtab_open(RES_RULE_ITEMS, &t);
	for (uint8_t k = 0; k < nsv; k++) {
		if (sv[k].rec == carry) continue;
		wt += (uint8_t)rtab_word(&t, sv[k].v.item, offsetof(r_items_t, weight));
		if (sv[k].v.ammo != NONE16) wt += (uint8_t)rtab_word(&t, sv[k].v.ammo, offsetof(r_items_t, weight));
	}
	return wt;
}

// Цвета строки веса (InventoryState::updateStats): текст — textWeight, вес/сила — weight: color,
// при перегрузе (вес больше силы) — color2. Цвета виджет берёт до текста — ставятся заранее
static void weight_colors(void)
{
	uint8_t over = 0, str;
	if (bm) {                                    // в бою на месте веса — время (textTUs)
		ui_raw[1][0] = ui_raw[1][1] = ui_color_in(UI_SCR_INVENTORY, UI_EL_TEXTTUS, 0);
		return;
	}
	if (sel_sol != NONE8) {
		sol_armor(&str);
		over = sol_weight() > str;
	}
	ui_raw[1][0] = ui_color_in(UI_SCR_INVENTORY, UI_EL_TEXTWEIGHT, 0);
	ui_raw[1][1] = ui_color_in(UI_SCR_INVENTORY, UI_EL_WEIGHT, over ? 1 : 0);
}

void inv_scr_text(uint8_t id, uint8_t slot, uint8_t row, char *buf) __banked
{
	(void)id; (void)row;
	soldier_t so;
	buf[0] = 0;
	if (sel_sol == NONE8 && (slot <= 1 || (slot >= 3 && slot <= 6))) return;   // экипажа нет
	if (bm && slot != 2 && slot != 7) {          // бой: имя юнита (getName), время; характеристик нет
		unit_t u;
		unit_get(&u);
		if (slot == 0) inv_unit_name(bm_u, buf);
		if (slot == 1 && bm_tu) {                // STR_TIME_UNITS_SHORT (_txtTus->setVisible(_tu))
			fmt_num(t1, u.tu, 0);
			str_fmt(buf, str_get(STR_TIME_UNITS_SHORT), t1, "");
		}
		return;
	}
	switch (slot) {
	case 0:
		soldier_get(sel_sol, &so);
		strcpy(buf, so.name);
		break;
	case 2:                                      // предмет под курсором
		if (hover_item != NONE16) str_copy(inv_item_str(hover_item), buf, 40);
		break;
	case 7:                                      // патронов в оружии под курсором
		if (hover_ammo == NONE16 || hover_rounds == 0xFF) break;   // 0xFF — подсказка «чем заряжать»
		fmt_num(t1, hover_rounds, 0);
		str_fmt(buf, str_get(STR_AMMO_ROUNDS_LEFT), t1, "");
		break;
	case 3: case 4: case 5: case 6: {            // меткость, реакции, пси-навык и сила
		soldier_get(sel_sol, &so);
		uint16_t str_id = slot == 3 ? STR_ACCURACY_SHORT : slot == 4 ? STR_REACTIONS_SHORT
			: slot == 5 ? STR_PSIONIC_SKILL_SHORT : STR_PSIONIC_STRENGTH_SHORT;
		uint8_t v = slot == 3 ? so.cur.firing : slot == 4 ? so.cur.reactions
			: slot == 5 ? so.cur.psi_skill : so.cur.psi_strength;
		if (slot >= 5 && !so.cur.psi_skill) break;   // пси — только у обученных (как в оригинале)
		fmt_num(t1, v, 0);
		str_fmt(buf, str_get(str_id), t1, "");
		break;
	}
	case 1:                                      // «Вес>{ALT}вес/сила» (STR_WEIGHT)
		soldier_get(sel_sol, &so);
		fmt_num(t1, sol_weight(), 0);
		fmt_num(t2, so.cur.strength, 0);
		str_fmt(buf, str_get(STR_WEIGHT), t1, t2);
		break;
	}
}

// Экипаж корабля: номер бойца в state по его месту в списке. В бою — юниты игрока с инвентарём
// по порядку юнитов (selectNextPlayerUnit(checkInventory)): бойцы и захваченные разумом пришельцы
static uint8_t crew_nth(uint8_t n)
{
	soldier_t so;
	uint8_t k = 0;
	if (bm) {
		for (uint8_t i = 0; i < bm_n; i++) {
			if (!inv_has(i)) continue;
			if (k == n) return i;
			k++;
		}
		return NONE8;
	}
	for (uint8_t i = 0; i < ST->nsoldiers; i++) {
		soldier_get(i, &so);
		if (so.base == NONE8 || so.craft != ctx.craft) continue;
		if (k == n) return i;
		k++;
	}
	return NONE8;
}

// Сколько их; в бою — за один проход по юнитам (crew_nth каждый раз перебирает всех)
static uint8_t crew_count(void)
{
	uint8_t k = 0;
	if (bm) {
		for (uint8_t i = 0; i < bm_n; i++) if (inv_has(i)) k++;
		return k;
	}
	while (crew_nth(k) != NONE8) k++;
	return k;
}

uint8_t inv_scr_event(uint8_t id, uint8_t ev, uint8_t arg) __banked
{
	(void)id;
	switch (ev) {
	case EVT_OPEN:
		secs_load();
		c_grid = ui_color_in(UI_SCR_INVENTORY, UI_EL_GRID, 0);      // UFO 8, TFTD 5
		c_slots = ui_color_in(UI_SCR_INVENTORY, UI_EL_TEXTSLOTS, 0);
		c_num = ui_color_in(UI_SCR_INVENTORY, UI_EL_NUMSTACK, 0);
		crew_i = 0;
		carry = INV_NONE;
		carry_on = 0;
		part = 0;
		ground_x = 0;
		bm_wt = 0;
		pr_win = 0;
		pr_fr = pr_q = 0;
		pr_tm = (uint8_t)frames;
		hover_item = hover_ammo = NONE16;
		if (bm && inv_has(bm_u))                 // бой: начать с выбранного (без инвентаря — с первого)
			for (uint8_t i = 0; i < bm_u; i++) if (inv_has(i)) crew_i++;
		sel_sol = crew_nth(crew_i);
		if (bm && sel_sol != NONE8) bm_u = sel_sol;
		sol_load();
		ground_arrange();
		weight_colors();
		break;
	case EVT_DRAW: {
		// Слои как в InventoryState: кукла, затем инвентарь — сетка с чёрными клетками (стирает
		// прежние предметы) и предметы; несомый — последним, поверх всего
		// и значки взведённых гранат; окно таймера — поверх всего
		uint16_t m = part;
		uint8_t full = !m;
		part = 0;
		if (pr_win && !full) break;              // под окном таймера ничего не меняется
		carry_hide();
		if (full) { draw_soldier(0, 0, 320, 200); m = P_ALL; }
		draw_grid(m, full || (m & P_LABELS));
		draw_items(m);
		draw_primers();
		if (full) draw_ammo();
		if (bm_wt) draw_warn();
		if (pr_win) pr_draw();
		else carry_show();
		break;
	}
	case EVT_CLOSE:                              // бой: руки на спрайтах, кадры пуль и пол — заново
		if (bm) {                            // руки, кадры пуль, пол, вид и выбранный — scr_inv2.c (банк 27 полон)
			inv_close_bat(bm_page, bm_n, bm_tu ? bm_u : 0xFF);
			bm = 0;
		}
		break;
	case EVT_TICK: {                             // подпись предмета под курсором и несомый за ним
		if (pr_win) break;                       // окно таймера поверх: инвентарь стоит
		if (bm_wt && !--bm_wt) {                 // предупреждение погасло — земля под ним заново
			carry_hide();
			part |= P_SEC(INV_GROUND) | P_CARRY;
			ui_dirty(9);
		}
		uint8_t f = (uint8_t)frames, d = f - pr_tm;
		pr_tm = f;
		if (d > 7) d = 7;
		pr_q += d * 4;                           // _animTimer 125 мс = 6.25 кадра 50 Гц
		if (pr_q >= 25) {
			uint8_t any = 0;
			pr_q -= 25;
			pr_fr = (pr_fr + 1) & 7;
			for (uint8_t i = 0; i < sizeof sv_pr; i++) any |= sv_pr[i] | g_pr[i];
			if (any) {                           // несомый — поверх значков: снова в EVT_DRAW
				if (carry_on) { carry_hide(); part |= P_CARRY; ui_dirty(9); }
				draw_primers();
			}
		}
		uint16_t it = hover_item, am = hover_ammo;
		uint8_t rn = hover_rounds;
		if (carry == INV_NONE) {                 // с предметом в руке подпись не меняется (invMouseOver)
			uint8_t cx, cy, slot = hit_slot(cursor_x, cursor_y, &cx, &cy);
			it = am = NONE16;
			rn = 0;
			if (slot != 0xFF && secs[slot].type == 2) {
				uint16_t g = ground_item(cx, cy, 0);
				if (g != NONE16) it = g;
			} else if (slot != 0xFF) {
				uint8_t k = item_at(slot, cx, cy);
				if (k != 0xFF) { it = sv[k].v.item; am = sv[k].v.ammo; rn = (uint8_t)sv[k].v.rounds; }
			}
			// оружие без обоймы — в окошке обоймы та, что к нему подходит, без «патронов осталось»
			// (пожелание пользователя 2026-12-10: непонятно, чем заряжать; в оригинале окошко пусто)
			if (it != NONE16 && am == NONE16 && (am = inv_ammo_first(it)) != NONE16) rn = 0xFF;
		}
		uint8_t moved = carry != INV_NONE && (cursor_x != carry_x || cursor_y != carry_y);
		if (it == hover_item && am == hover_ammo && rn == hover_rounds && !moved) break;
		carry_hide();                            // надписи — по чистому экрану, несомый — после них
		if (it != hover_item) { hover_item = it; ui_dirty(2); }
		if (am != hover_ammo || rn != hover_rounds) {
			hover_ammo = am;
			hover_rounds = rn;
			draw_ammo();
			ui_dirty(7);
		}
		part |= P_CARRY;
		ui_dirty(9);
		break;
	}
	case EVT_BUTTON:
		if (pr_win) {                            // окно таймера: кнопка — взвести, правая кнопка (и ESC) —
			uint8_t h = 0xFF;                    //   закрыть (PrimeGrenadeState::handle, btnClick)
			if (!ui_arrow_max && arg != 6) {
				if (arg != 1) break;
				h = gr_hit(ui_click_x, ui_click_y);
				if (h == 0xFF) break;
			}
			pr_close(h);
			ui_dirty(9);
			break;
		}
		carry_hide();                            // экран под несомым меняется: он снова — в EVT_DRAW
		if (arg == 1) {                          // клик по кукле, слотам или земле
			if (ui_arrow_max) {
				if (carry != INV_NONE) carry_cancel();
				else right_click(ui_click_x, ui_click_y);
			} else click_at(ui_click_x, ui_click_y);
			weight_colors();
			ui_dirty(1);
		} else if (arg == 4) {
			if (unload_weapon()) {               // подпись и обойма под курсором — пустые (btnUnloadClick)
				hover_item = hover_ammo = NONE16;
				draw_ammo();
				weight_colors();
				ui_dirty(1);
				ui_dirty(2);
				ui_dirty(7);
			}
		} else if (arg == 5) {                   // следующая страница земли, за последней — первая
			ground_x = gl_xmax >= ground_x + gl_sx ? ground_x + gl_sx : 0;
			part |= P_SEC(INV_GROUND);
		} else if (carry == INV_NONE) {          // с предметом в руке не уйти и не сменить бойца
			uint8_t n = crew_count();
			if (arg == 6) { UI_GO(A_POP, 0); break; }
			if (!n || sel_sol == NONE8) break;
			if (arg == 2) crew_i = crew_i ? crew_i - 1 : n - 1;
			else if (arg == 3) crew_i = crew_i + 1 < n ? crew_i + 1 : 0;
			else break;
			sel_sol = crew_nth(crew_i);
			if (bm) { bm_u = sel_sol; ground_arrange(); ground_x = 0; }   // у другого бойца — своя клетка
			sol_load();
			weight_colors();
			part = 0;
			UI_GO(A_REDRAW, 0);                  // кукла другой брони — прежнюю стирает только фон
			break;
		}
		part |= P_CARRY;
		ui_dirty(9);
		break;
	}
	return 0;
}
