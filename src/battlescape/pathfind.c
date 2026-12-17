// Поиск пути по клеткам боя (16_battlescape_plan.md §5.4, порт Pathfinding оригинала —
// пока без «больших стен», приседания и полёта). Вынесен в свой банк: экран боя (банк 28)
// уже занимал всю страницу.
//
// Что учитывается: пол под ногами, объект в клетке, стены между клетками, цена прохода
// (MCD.TU_Walk, 255 — не пройти) и переходы между этажами — вверх по ступеням
// (T_Level <= -16) и вниз, если под ногами нет пола. Двери проходимы: боец откроет их
// шагом, как в оригинале (у закрытой двери цена не 255, и isBlocked её не считает преградой).
//
// Волна — Беллман–Форд с очередью: цена шага разная, и найденное первым не всегда дешевле,
// поэтому клетка переоткрывается, если к ней нашли путь дешевле.
//
// Скорость (замеры 2026-09-21, карта 40x40): сперва волна читала карту дальним чтением на
// каждое соседство, и один щелчок думал 165 кадров (3.3 с). Что сделано:
//   - клетки этажа сворачиваются в слепок по байту на клетку (pathfind.h, PC_*), и карта
//     при этом читается рядами — одно far_read на ряд вместо чтения на клетку;
//   - волна идёт в окне вокруг начала и цели (PF_MARGIN); не дошли — второй заход без
//     границ. Почти все щелчки рядом с бойцом, а полная волна на Z80 стоит больше секунды.
//   - (2026-12-04) волна и разбор клеток слепка — на ассемблере (pathfind_s.s): на ходу ИИ большой
//     карты поиск пути был ~27 % времени, стал ~14 %.
// Клетки других этажей (ступени, падение) читаются по месту (cell_at) — на многоэтажных картах их
// десятки тысяч за ход ИИ.
//
// Карты шире 64 (суда TFTD — 70x70): таблицы волны — 64x64, волна идёт в окне 64x64 вокруг
// начала и цели (pf_ox, pf_oy — его угол на карте). Бюджет времени — байт, шаг стоит от 4:
// дальше 63 клеток путь всё равно не дотянется.
#include <stdint.h>
#include <string.h>
#include "pages.h"
#include "far.h"
#include "pathfind.h"
#include "units.h"

extern uint8_t nunits;                   // scr_battle.c (Win1)

// В начале пути стоит крупный (2x2) юнит: искать путь для всех четырёх его клеток
static uint8_t big_at(uint8_t x, uint8_t y, uint8_t z)
{
	unit_t u;
	for (uint8_t i = 0; i < nunits; i++) {
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		if (u.alive && u.size > 1 && u.x == x && u.y == y && u.z == z) return 1;
	}
	return 0;
}

#define PF_W      64
#define PF_MARGIN 6            // запас окна поиска вокруг начала и цели (в клетках)
#define PF_COST(x, y)  (pf[(uint16_t)(y) * PF_W + (x)])
#define PF_FROM(x, y)  (pf[4096 + (uint16_t)(y) * PF_W + (x)])
#define PF_CELL(x, y)  (pf[PF_CACHE + (uint16_t)(y) * PF_W + (x)])

const int8_t pf_dx[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
const int8_t pf_dy[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };

// Стены между клетками (Pathfinding::isBlocked, направления 0..7) — тройки (dx, dy, слот) от клетки,
// из которой шагаем (слот 1 — западная стена, 2 — северная): pathfind_s.s wblk

// Память банка (tools/build.ps1 ram = #BF00): Win1 полон
static far_t __at(0xBF00) pf_cells;
static uint8_t __at(0xBF04) pf_sx;           // окно волны (не больше PF_W)
static uint8_t __at(0xBF05) pf_sy;
static uint8_t __at(0xBF06) pf_z;
static uint8_t __at(0xBF07) pf_step;
static uint8_t __at(0xBF08) pf_mx;           // размер карты
static uint8_t __at(0xBF09) pf_my;
static uint8_t __at(0xBF0A) pf_ox;           // угол окна на ней
static uint8_t __at(0xBF0B) pf_oy;
static uint8_t __at(0xBF0C) pf_near;         // #A5 — следующий поиск только в малом окне (pf_near_once)
static uint8_t __at(0xBF0D) pf_part;         // #A5 — не дошли: путь к ближайшей к цели клетке
static uint8_t __at(0xBF0E) pf_mg;           // запас окна на следующий поиск (pf_margin_once), 0 — PF_MARGIN
static uint8_t __at(0xBF0F) pf_pg;           // последняя волна: рабочая страница,
static uint8_t __at(0xBF10) pf_fx;           //   начало в окне (pf_reach_cost, pf_back)
static uint8_t __at(0xBF11) pf_fy;
// Волна на ассемблере (pathfind_s.s pf_wave): вход и выход — здесь, дальше — её рабочие поля
typedef struct {
	uint8_t bx0, by0, bx1, by1;     // окно захода
	uint8_t budget, sz, part;       // бюджет, этажей, искать ближайшую к цели
	uint8_t tx, ty;                 // цель в окне
	uint8_t pbd, pbx, pby;          // ближайшая к цели достижимая клетка
	uint16_t head, tail;            // очередь
	uint8_t qx, qy, qz;             // клетка для pf_cfar
	uint8_t work[13];
	const uint8_t *rp;              // pf_crow: части клеток ряда с W.bx0
	uint8_t ry;                     //   ряд
	uint8_t work2[4];
} pfw_t;
static pfw_t __at(0xBF20) W;            // до #BF46
static uint8_t __at(0xBF80) pf_smark[PF_W];   // pf_crow: северная стена от соседа сверху (большая стена)
void pf_wave(void);
void pf_crow(void);

void pf_near_once(void) __banked
{
	pf_near = 0xA5;
}

void pf_partial_once(void) __banked
{
	pf_part = 0xA5;
}

void pf_margin_once(uint8_t m) __banked
{
	pf_mg = m;
}

// Путь по таблице «откуда пришли» от (fx, fy) до (tx, ty) окна: первые maxlen шагов (длиннее —
// обрезается: ИИ идёт, пока хватает времени, как по полному пути Pathfinding::calculate)
static uint8_t trace(const uint8_t *pf, uint8_t fx, uint8_t fy, uint8_t tx, uint8_t ty, uint8_t *path, uint8_t maxlen)
{
	if (PF_COST(tx, ty) == 0xFF) return 0;
	uint8_t x = tx, y = ty, len = 0;
	while ((x != fx || y != fy) && len < 255) {
		uint8_t d = PF_FROM(x, y) & 7;
		x = (uint8_t)((int16_t)x - pf_dx[d]);
		y = (uint8_t)((int16_t)y - pf_dy[d]);
		len++;
	}
	if (x != fx || y != fy) return 0;
	uint8_t n = len < maxlen ? len : maxlen;
	x = tx; y = ty;
	for (uint8_t i = len; i; i--) {
		uint8_t d = PF_FROM(x, y) & 7;
		if (i <= n) path[i - 1] = d;
		x = (uint8_t)((int16_t)x - pf_dx[d]);
		y = (uint8_t)((int16_t)y - pf_dy[d]);
	}
	return n;
}

// Клетка карты -> окно последней волны; 0 — вне окна
static uint8_t in_win(uint8_t *x, uint8_t *y)
{
	uint8_t wx = (uint8_t)(*x - pf_ox), wy = (uint8_t)(*y - pf_oy);
	if (wx >= pf_sx || wy >= pf_sy) return 0;
	*x = wx; *y = wy;
	return 1;
}

uint8_t pf_reach_cost(uint8_t x, uint8_t y, uint8_t z) __banked
{
	uint8_t r = 0xFF, pg = pf_pg;
	if (pg == PG_NONE || !in_win(&x, &y)) return r;
	uint8_t old = pg_map3(pg);
	const uint8_t *pf = (const uint8_t *)0xC000;
	if ((uint8_t)(PF_FROM(x, y) >> 3) == z) r = PF_COST(x, y);
	pg_map3(old);
	return r;
}

uint8_t pf_back(uint8_t x, uint8_t y, uint8_t *path, uint8_t maxlen) __banked
{
	uint8_t pg = pf_pg;
	if (pg == PG_NONE || !in_win(&x, &y)) return 0;
	uint8_t old = pg_map3(pg);
	uint8_t n = trace((const uint8_t *)0xC000, pf_fx, pf_fy, x, y, path, maxlen);
	pg_map3(old);
	return n;
}

// Клетка карты (координаты окна): номер считается в 16 битах и умножается на 4 сдвигом —
// 32-битное умножение здесь обходилось дороже самого чтения.
static void cell_at(uint8_t x, uint8_t y, uint8_t z, uint8_t *c)
{
	uint16_t idx = (uint16_t)(((uint16_t)z * pf_my + (uint8_t)(y + pf_oy)) * pf_mx + (uint8_t)(x + pf_ox));
	far_read(pf_cells + ((uint32_t)idx << 2), c, 4);
}

// Четыре части клетки -> байт слепка (pathfind_s.s cpk; был cell_pack на C, ряды — pf_crow):
//   - стены W и N — западная и северная части, которые не пройти (TU_Walk 255);
//   - большие стены объекта (MCD.Big_Wall; Pathfinding::isBlocked с O_WESTWALL / O_NORTHWALL /
//     O_BIGWALL): стенка с запада или севера (4, 5, 9) — стена этой клетки, с востока или юга (6, 7,
//     8) — стена соседа (её ставит pf_crow: при 1–3 и 8 — восточному и южному, 6 — восточному,
//     7 — южному). Блок (1) не пускает наискосок мимо себя — стенами со всех четырёх сторон клетки.
//     Диагональ (2 NESW, 3 NWSE) в клетке, которую не пройти, — цена-метка 1 / 2 вместо 0 (шаг стоит
//     от 4, настоящей такой не бывает) без стен: волна не пускает наискосок мимо неё только поперёк
//     диагонали, вдоль — можно (isBlocked, исключение BIGWALLNESW / NWSE; 2026-12-11). Клетку с
//     диагональю, которую пройти можно или где нет пола, — по-прежнему стенами со всех сторон;
//   - ступени — меньший T_Level пола и объекта <= -16; нет пола — части пола нет или No_Floor;
//   - цена входа: пол плюс объект (байтом; объект 255 — не пройти), меньше шага — шаг, нулевая без
//     объекта — шаг, не больше 15.
uint8_t pf_cpack(const uint8_t *c);

// Слепок клетки чужого этажа (ступени и падение) для волны на ассемблере (pathfind_s.s ci: свой
// этаж — из слепка PF_CELL, чужой — читаем карту): клетка — W.qx, qy, qz
uint8_t pf_cfar(void)
{
	uint8_t c[4];
	cell_at(W.qx, W.qy, W.qz, c);
	return pf_cpack(c);
}

uint8_t pf_find(const pf_req_t *q, uint8_t *path, uint8_t maxlen) __banked
{
	uint8_t near = pf_near == 0xA5, part = pf_part == 0xA5;   // просьбы — на один поиск
	uint8_t big = big_at(q->fx, q->fy, q->z);
	uint8_t pbd = 0xFF, pbx = 0, pby = 0, mg = pf_mg;
	if (!mg || mg > 16) mg = PF_MARGIN;          // память банка при старте — не обнулена
	pf_near = pf_part = pf_mg = 0;
	pf_pg = PG_NONE;                             // волны нет, пока не начата
	if (q->page == PG_NONE || q->tx >= q->sx || q->ty >= q->sy) return 0;
	// Окно волны на карте: вся карта, если влезает, иначе 64 клетки вокруг середины пути
	pf_mx = q->sx; pf_my = q->sy;
	pf_ox = pf_oy = 0;
	if (q->sx > PF_W) {
		uint8_t m = (uint8_t)(((uint16_t)q->fx + q->tx) >> 1);
		pf_ox = m > 31 ? (uint8_t)(m - 31) : 0;
		if (pf_ox > q->sx - PF_W) pf_ox = (uint8_t)(q->sx - PF_W);
	}
	if (q->sy > PF_W) {
		uint8_t m = (uint8_t)(((uint16_t)q->fy + q->ty) >> 1);
		pf_oy = m > 31 ? (uint8_t)(m - 31) : 0;
		if (pf_oy > q->sy - PF_W) pf_oy = (uint8_t)(q->sy - PF_W);
	}
	uint8_t fx = (uint8_t)(q->fx - pf_ox), fy = (uint8_t)(q->fy - pf_oy);   // в окне
	uint8_t tx = (uint8_t)(q->tx - pf_ox), ty = (uint8_t)(q->ty - pf_oy);
	if (fx >= PF_W || fy >= PF_W || tx >= PF_W || ty >= PF_W) return 0;   // дальше 63 — не дойти
	pf_fx = fx; pf_fy = fy; pf_pg = q->page;
	pf_cells = q->cells; pf_z = q->z;
	pf_sx = q->sx > PF_W ? PF_W : q->sx; pf_sy = q->sy > PF_W ? PF_W : q->sy;
	pf_step = q->step;
	uint8_t old = pg_map3(q->page);
	uint8_t *pf = (uint8_t *)0xC000;
	uint16_t *queue = (uint16_t *)(pf + PF_QUEUE);
	// Окно поиска: вокруг начала и цели с запасом. Не дошли — второй заход по всей карте.
	uint8_t bx0 = fx < tx ? fx : tx, bx1 = fx > tx ? fx : tx;
	uint8_t by0 = fy < ty ? fy : ty, by1 = fy > ty ? fy : ty;
	bx0 = bx0 > mg ? (uint8_t)(bx0 - mg) : 0;
	by0 = by0 > mg ? (uint8_t)(by0 - mg) : 0;
	bx1 = (uint8_t)(bx1 + mg);
	by1 = (uint8_t)(by1 + mg);
	if (bx1 >= pf_sx) bx1 = (uint8_t)(pf_sx - 1);
	if (by1 >= pf_sy) by1 = (uint8_t)(pf_sy - 1);
	for (uint8_t pass = 0; pass < 2; pass++) {
		if (pass) {                  // второй заход — всё окно
			bx0 = 0; by0 = 0;
			bx1 = (uint8_t)(pf_sx - 1); by1 = (uint8_t)(pf_sy - 1);
		}
		{                            // слепок клеток окна: карта читается рядами
			// клетка и большие стены соседям — pathfind_s.s pf_crow по ряду
			// (2026-12-04; на C это было ~7 % хода ИИ)
			uint8_t rowbuf[PF_W * 4];
			uint16_t rb = (uint16_t)(bx1 - bx0 + 1) * 4;
			memset(pf_smark, 0, sizeof pf_smark);
			far_t ra = pf_cells + ((uint32_t)(((uint16_t)q->z * pf_my + (uint8_t)(by0 + pf_oy)) * pf_mx
				+ (uint8_t)(bx0 + pf_ox)) << 2);
			uint16_t step = (uint16_t)pf_mx * 4;
			W.bx0 = bx0; W.bx1 = bx1; W.rp = rowbuf;
			for (uint8_t y = by0; y <= by1; y++, ra += step) {
				far_read(ra, rowbuf, rb);
				W.ry = y;
				pf_crow();
			}
		}
		if (big) {                               // крупный (Pathfinding::getTUCost, size 1: части x..x+1, y..y+1): клетка годна, если
			// проходимы все четыре и между ними нет стен; цена — среднее по частям (:534). Стены по краям не нужны: при шаге
			// на клетку каждая пересекаемая грань — внутри старого или нового квадрата. Флаги стен и ступеней — нули (по ступеням
			// крупный не поднимается — у нас)
			for (uint8_t y = by0; y <= by1; y++) {
				uint8_t *p = &PF_CELL(bx0, y);
				for (uint8_t x = bx0; x <= bx1; x++, p++) {
					uint8_t v = 0;
					if (x < bx1 && y < by1) {
						uint8_t a = p[0], b = p[1], c = p[PF_W], d = p[PF_W + 1];   // цена 1, 2 — метки диагональных стен
						if (a > 0x2F && b > 0x2F && c > 0x2F && d > 0x2F && !((b | d) & PC_WEST) && !((c | d) & PC_NORTH))
							v = (uint8_t)((uint8_t)(((a >> 4) + (b >> 4) + (c >> 4) + (d >> 4)) >> 2) << 4);
					}
					*p = v;
				}
			}
		}
		memset(pf, 0xFF, 4096);
		pbx = fx; pby = fy;                          // ближе, чем стоит, — иначе пути нет
		pbd = fx > tx ? fx - tx : tx - fx;
		if ((uint8_t)(fy > ty ? fy - ty : ty - fy) > pbd) pbd = fy > ty ? fy - ty : ty - fy;
		PF_COST(fx, fy) = 0;
		PF_FROM(fx, fy) = (uint8_t)(q->z << 3);   // в старших битах — этаж клетки
		queue[0] = (uint16_t)fy * PF_W + fx;
		// Волна (pathfind_s.s pf_wave, 2026-12-04; был цикл на C — ~22 % хода ИИ): из очереди — клетка,
		// по направлениям 0..7 сосед в окне захода; этаж после шага (Pathfinding::getTUCost) — вверх по
		// ступеням, вниз, пока под ногами нет пола; цена входа из слепка, наискось — в полтора раза;
		// дальше бюджета или не дешевле прежней — мимо; стена между клетками (Pathfinding::isBlocked,
		// тройки blk в pathfind_s.s) — мимо; иначе цена, откуда, ближайшая к цели (part) и в очередь.
		// Очередь переполнилась (хвост догнал голову) — волна обрывается
		W.bx0 = bx0; W.by0 = by0; W.bx1 = bx1; W.by1 = by1;
		W.budget = q->budget; W.sz = q->sz; W.part = part;
		W.tx = tx; W.ty = ty; W.pbd = pbd; W.pbx = pbx; W.pby = pby;
		W.head = 0; W.tail = 1;
		pf_wave();
		pbd = W.pbd; pbx = W.pbx; pby = W.pby;
		if (PF_COST(tx, ty) != 0xFF) break;           // дошли
		if (!bx0 && !by0 && bx1 == pf_sx - 1 && by1 == pf_sy - 1) break;   // и так всё окно
		if (near) break;                              // просили без второго захода (бегство, патруль)
	}
	if (part && PF_COST(tx, ty) == 0xFF) { tx = pbx; ty = pby; }   // не дошли: к ближайшей к цели
	uint8_t n = trace(pf, fx, fy, tx, ty, path, maxlen);   // путь — от цели назад
	pg_map3(old);
	return n;
}
