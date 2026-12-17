// Вид наземного боя (банк 28): отрисовка карты, юнитов, курсора клетки и стрелки, камера и
// фазы ходьбы (16_battlescape_plan.md §8, 17_battle_render.md). Логика боя — экран
// scr_battle.c (банк 31): он решает, что происходит, и говорит виду, что перерисовать (bview.h).
//
// Геометрия (Camera::convertMapToScreen): X = (x - y) * 16, Y = (x + y) * 8 - z * 24; спрайт
// клетки 32x40, вертикальное смещение части — MCD.P_Level. Порядок художника: уровни снизу
// вверх, внутри уровня — ряды Y, внутри ряда X (перекрывающие клетки идут позже), внутри
// клетки — пол, западная стена, северная стена, объект.
#include <stdint.h>
#include <string.h>
#include "tsconf.h"
#include "memmap.h"
#include "res.h"
#include "ui.h"
#include "gfx.h"
#include "input.h"
#include "far.h"
#include "pages.h"
#include "bspr.h"
#include "bbreath.h"
#include "units.h"
#include "loader.h"
#include "pathfind.h"
#include "vision.h"
#include "bview.h"
#include "bwalk.h"
#include "bsprite.h"
#include "bsmoke.h"
#include "blight.h"

#define VIEW_H     144               // окно карты; ниже — панель ICONS (56 строк)
#define TILE_W     32
#define TILE_H     40
#define MAP_MAXX   64                // предел ширины карты (буфер ряда)

static uint8_t m_sx, m_sy, m_sz;
static uint8_t level;                // этаж камеры
// Показывать все этажи снизу до текущего или только текущий: кнопка «1/2» на панели,
// в оригинале Camera::toggleShowAllLayers. С одним этажом крыша корабля не мешает смотреть
// внутрь, но верхние этажи не видны — как в оригинале.
static uint8_t all_levels = 1;
int16_t cam_x, cam_y;                // начало координат карты на экране (и bwalk.c, blight.c)
int16_t vx_lo, vx_hi;                // мировой диапазон X, который сейчас нарисован (Y — vy_lo, vy_hi; bview.h)
static uint8_t __at(0xBC00) tile_y[256];   // вертикальное смещение тайла (MCD.P_Level) — память банка
static far_t cells;                  // начало клеток карты
static uint8_t loaded;
static uint8_t __at(0xBD00) row[MAP_MAXX * 4];   // ряд клеток карты (Win1 занято, стек в Win0 мал)
// Туман войны ряда (vision.h FOG_*): неразведанное не рисуется. В оригинале оно — силуэт цвета 15
// (blitNShade с тенью 16, Map.cpp:659), а цвет 15 в палитре боя чёрный, как и фон; разница — только
// там, где ближняя неразведанная клетка закрыла бы дальнюю разведанную (16 §5.2, §8.3c)
static uint8_t __at(0xBE00) fogrow[MAP_MAXX];
static uint8_t __at(0xBEA0) fog_pg;      // страница тумана (bv_load; Win1 полон)
// Кадры тайлсета в готовом для блита виде (17_battle_render.md §2): при загрузке карты записи
// SPRSET (x, y, w, h, смещение/2) разворачиваются так, чтобы в кадре не осталось ни 32-битной
// арифметики far_t, ни делений — только сложения.
//   [0] страница источника, [1..2] смещение в ней, [3] DMALEN (w/2-1), [4] высота,
//   [5] dx, [6] dy (угол кадра в ячейке), [7] ширина
static uint8_t __at(0xB400) tile_tab[256 * TE_SIZE];

// Юниты (runit_t, bview.h): их приносит логика через рабочую страницу (bv_sync). Спрайт юнита —
// список частей (руки, ноги, торс, предметы в руках, как UnitSprite), его собирает bsprite.c
// (банк 20) в TV_UPD; вид только выкладывает части (draw_pd).
// Память банка (build.ps1 ram = #B190): код вида кончается ниже, с #B300 — рабочие таблицы.
static runit_t __at(0xB190) units[MAX_BUNITS];
static uint8_t __at(0xB2D0) rl[MAX_BUNITS];   // юниты текущего ряда сборки (build_range)
static uint8_t __at(0xB2F8) rn;
static uint8_t nunits;
static uint8_t sel;                      // выбранный боец: над ним стрелка
// #BEB0..#BEEF и #BF00..#BFFF свободны (были кадры листа бойца: стойка и колено)
// Стрелка над выбранным бойцом (Map::init, Map::drawTerrain): жёлтая (блок 1 палитры) с чёрной
// каймой, качается с кадром анимации боя (100 мс, arrowBob). С 2026-12-10 — аппаратные спрайты TSU
// (bspr.c arrow_spr): её качание перерисовывало кусок карты раз в 100 мс (~кадр, до 40 % времени
// открывания двери). В копию карты под окном её кладёт bwalk.c bv_snap_copy (пиксели — TL_ARROW).
// огонь и дым (bfx.c fl_rebuild -> TL_SM): кадры SMOKE.PCK и клетки x, y, z, кадр | #80 — огонь
static uint8_t __at(0xBEC0) sm_te[SM_FR * TE_SIZE];   // до #BEE8; кадр 4 — огонь на горящем юните
static uint8_t __at(0xBEF0) sm_n;
static uint8_t __at(0xBEE8) ufb[MAX_BUNITS / 8];     // горит юнит (bsmoke.c uf) — бит на юнита, build_range
static uint8_t __at(0xBF00) sm[SM_MAX][3];            // до #BFD8
static uint8_t __at(0xBFD8) zl[MAX_BUNITS];           // юниты этажа сборки (build_range), до #C000
uint8_t ar_on;
static uint8_t fx_n;                     // спрайтов поверх вида (bv_fx, записи — loader.h TV_FX)
int16_t ar_x, ar_y;                      // где стоит (мировые)

// Ходьба — bwalk.c (банк 32): её состояние (wk_*) вид только читает
extern volatile uint16_t frames;         // crt0.s
static uint8_t pf_page = PG_NONE;        // рабочая страница боя (таблицы — во второй)

// Курсор клетки — как в оригинале (Map.cpp:679 и :968): рамка клетки в CURSOR.PCK разрезана
// на две части. Задняя (кадр 0) рисуется до содержимого клетки, передняя (кадр 3) — после
// бойца, поэтому рамка охватывает клетку объёмно: боец стоит внутри неё, а не поверх.
// Аппаратным спрайтом такого не сделать — спрайты TSU всегда поверх графики.
// Кадры CURSOR.PCK (в cur_tab по порядку): 0 и 1 — задняя половина рамки, 3 и 4 — передняя (на
// клетке юнит — мигают 0/1 и 3/4 раз в 100 мс: _animFrame % 2, пусто — красные 0 и 3), 6 — красный
// прицел, 7..10 — жёлтый анимированный прицел над юнитом (7 + _animFrame / 2)
#define CUR_FRAMES 9
static uint8_t __at(0xB340) cur_tab[CUR_FRAMES * TE_SIZE];   // до #B388
// Предметы на полу (bv_floor, loader.h TV_FLOOR): x, y, z, слот кадра; кадры FLOOROB по слотам
static uint8_t __at(0xB388) fl[FI_MAX][4];   // до #B3E8
static uint8_t __at(0xB3E8) fl_n;
// Тень клетки для её кадров (Ф2, 25 §4.2): старшая тетрада байта тумана — блиты scr_battle_s.s берут
// затенённую копию кадра (кэш — банк 41); курсор, стрелка и пуля — без тени. #B3EA — запись-копия
static uint8_t __at(0xB3E9) dl_sh;
static uint8_t __at(0xBE40) fl_te[FL_MAX * TE_SIZE];   // до #BEA0
static uint8_t cur_on, cur_cx, cur_cy;   // курсор на клетке (cur_cx, cur_cy) текущего этажа
static uint8_t cur_aim;                  // курсор прицела (CT_AIM)
static uint8_t cur_anim;                 // _animFrame: 0..7, шаг 100 мс

// Дисплей-лист (17_battle_render.md §2): вид раскладывается в список готовых команд DMA —
// по 8 байт, ровно то, что выгружается в регистры. Строится при смене камеры, этажа или карты,
// а перерисовка становится циклом «прочитал 8 байт — записал 8 портов».
// Список живёт в двух страницах: карта миссии бывает 60x60 клеток в четыре этажа, и в одну
// страницу (2048 записей) вид перестал влезать — часть клеток просто не рисовалась.
#define DL_PAGE_N 2048                   // записей в странице (16 КБ / 8)
uint8_t dl_page = PG_NONE;               // первая из двух подряд (и scr_battle_s.s)
uint16_t dl_n;                       // записей в списке
uint8_t dl_ok;                       // список отвечает текущему виду (bview.h)

// Сплит-экран (17_battle_render.md §3): карта живёт в своём холсте и показывается смещениями
// GXOffs/GYOffs, а панель ICONS остаётся в основном холсте — на строке VIEW_H-1 строчное
// прерывание (crt0.s) переключает холст и смещения на панельные. Так камеру можно двигать
// регистрами, не перерисовывая ни карту, ни панель.
// GYOffs — не постоянное смещение, а значение, которым перезагружается счётчик строки
// видеопамяти; дальше он растёт сам. Поэтому на разрезе ставится номер строки панели, а
// смещения карты возвращаются за SPLIT_LEAD строк до картинки (запас на длинный обработчик
// кадра со счётчиком и вводом) — с поправкой на эти строки.
// Строка кадра, с которой идёт картинка 320x200 (50 Гц, кадр 320 строк: 32 гашения + 44 бордюра):
// REF/fpga/video/video_mode.v:176 (PENT_312 в tune.v выключен), в эмуляторе — raster R_320_200
// (unreal/.../video/draw.cpp). VSInt = v приходит на строке v, новое GYOffs — со следующей. Было 73:
// разрез на панель попадал на строку картинки 141, и под панелью три строки показывали буфер карты.
#define SPLIT_TOP  76
#define SPLIT_LEAD 0                 // за сколько строк до картинки вернуть смещения карты
// Карта — кольцо 512x512 на весь свой холст (раскладка Б, 17 §3): мировая точка (x, y) лежит в
// столбце (x + rb_x) & 511 и строке (y + rb_y) & 511 (начало выбирает полная сборка), камера — только GXOffs/GYOffs. Нарисован
// прямоугольник мира [vx_lo, vx_hi] x [vy_lo, vy_hi] (меньше кольца на вылет спрайтов — KEEP_X, KEEP_Y): пока окно внутри него,
// движение камеры — запись смещений без единого блита, вышло — дорисовываются въехавшие полосы.
// Полная сборка — окно с запасом PAD (с вылетом спрайтов за край — меньше кольца).
#define RING    512
#define PAD_X   80                   // 320 + 2*80 + 32 вылета = 512
#define PAD_Y   56                   // 144 + 2*56 = 256
#define STRIP_X 48                   // полоса дорисовывается с запасом вперёд — реже и дешевле
#define STRIP_Y 32
// Нарисованное держится меньше кольца на вылет спрайтов за край прямоугольника: клетки, задевшие
// его, рисуются целиком, и вылет за правый край по кольцу ложится на левый край нарисованного
// (за пределами карты оставались куски земли). Вылет по X — до 31 точки, по Y — до 64 (P_Level 24,
// спрайт 40) с запасом на бойца; полная сборка (480 x 256) укладывается.
#define KEEP_X  (RING - 32)
#define KEEP_Y  (RING - 96)
int16_t rb_x = 1024, rb_y = 1024;    // начало кольца: столбец (x + rb_x) & 511, строка (y + rb_y) & 511
                                     // (выбирает полная сборка — draw_map; bfxv.c и scr_battle_s.s тоже)
extern uint8_t split_gx, split_gy, split_on, split_phase, split_mark, map_canvas;
extern uint16_t map_gx, map_gy, split_line, vblank_line;
extern uint8_t in_prev_keys;             // input.s: клавиша, нажатая сейчас (0 — нет)

// Два холста карты (16 §8.3h п. 2, map.h CANVAS2_PAGE и CANVAS3_PAGE): видимый и скрытый.
// Полная перерисовка собирается в скрытом и показывается сменой холста в прерывании (crt0.s
// _map_canvas вместе со смещениями) — экран не гаснет и не собирается на глазах. Частичная тоже
// собирается в скрытом: прямоугольник гасится, все задевающие его клетки рисуются целиком, а в
// видимый уходит только прямоугольник одним DMA — спрайты соседей за его краем не ложатся поверх
// уже нарисованного в обход порядка художника. Вне прямоугольника скрытый холст — черновик.
#define CANVAS_X  (CANVAS2_PAGE ^ CANVAS3_PAGE)   // видимый ^ CANVAS_X — скрытый
uint8_t vis_pg;                          // первая страница видимого холста (0 — ещё не выбран)
uint8_t tgt_d;                           // и того, куда рисуют ring_fill и dl_run
static uint8_t away;                     // поверх боя открывали экран (инвентарь): сплит снят
// Камера, этаж и «все этажи» на момент ухода под окно (away 2): вернуть вид без пересборки можно,
// только если они те же
static int16_t aw_x, aw_y;
static uint8_t aw_l, aw_a;
int16_t vy_lo, vy_hi;                    // нарисованный мировой диапазон Y (X — vx_lo, vx_hi)

static void repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot);   // кусок вида (ниже)
static uint8_t arrow_calc(int16_t *px, int16_t *py);                     // место стрелки (ниже)

// Включить сплит: карта — из её холста, панель — из основного, со своей строки 144
static void split_start(void)
{
	split_on = 0;                        // на геоскейпе сплит включён (метка луча): пока меняем — выкл.
	map_gx = 0;                          // холст пока чёрный целиком — смещения любые
	map_gy = 0;
	split_gx = 0;
	split_gy = VIEW_H;                   // после разреза показываются строки панели (144..199)
	split_line = SPLIT_TOP + VIEW_H - 1;
	vblank_line = SPLIT_TOP - 1 - SPLIT_LEAD;
	split_phase = 0;
	split_mark = 0;                      // глобус включал метку луча без смещений (globe.s blit)
	map_canvas = vis_pg - SCREEN_PAGE;
	split_on = 1;
	TS_VSINTL = (uint8_t)split_line;
	TS_VSINTH = (uint8_t)(split_line >> 8);
}

static void split_stop(void)
{
	arrow_spr(-1, 0);                    // спрайт стрелки — только над видом карты
	split_on = 0;
	br_show();                           // и пузыри дыхания
	TS_VSINTL = 0;                       // кадровое прерывание — снова в начале кадра
	TS_VSINTH = 0;
	map_canvas = 0;                      // глобус (метка луча) берёт холст отсюда же
	TS_VPAGE = SCREEN_PAGE;
	TS_GXOFFSL = 0; TS_GXOFFSH = 0;
	TS_GYOFFSL = 0; TS_GYOFFSH = 0;
}

static void dma_wait(void)
{
	while (TS_DMASTATUS & DMASTATUS_ACT)
		;
}

// Прямоугольник кольца [lo, hi] x [top, bot] (мировые) — scr_battle_s.s: ring_fill гасит его в
// холсте tgt_d (DMA FILL), ring_copy переносит из скрытого холста в видимый (2D DMA)
void ring_fill(int16_t lo, int16_t hi, int16_t top, int16_t bot);
void ring_copy(int16_t lo, int16_t hi, int16_t top, int16_t bot);

// Погасить весь холст tgt_d (512x512 = 256 КБ, gfx_fill режет по видимому экрану)
#define fill_buf() ring_fill(-1024, RING - 1 - 1024, -1024, RING - 1 - 1024)   // всё кольцо (начало не важно)

// Кадр (запись tile_tab/unit_tab) -> команды списка: scr_battle_s.s. Вызывать, когда в Win3
// подключена страница списка (build_range переключает по рядам). dl_blit — кадр целиком (x —
// мировая, y — мировая), dl_blit_clip — в прямоугольнике [cx0, cx1) x [cy0, cy1)
void dl_blit(const uint8_t *e, int16_t x, int16_t y);
void dl_blit_clip(const uint8_t *e, int16_t x, int16_t y, int16_t cx0, int16_t cx1, int16_t cy0, int16_t cy1);
uint16_t dl_over;                        // сколько команд не влезло в список (диагностика)
void dl_run(void);                       // прогон списка в холст tgt_d (scr_battle_s.s)

// Кадр карты по номеру части: вертикальное смещение части (MCD.P_Level) учтено вызывающим
// Части клеток — целиком и в частичной перерисовке: обрезка по куску (dl_blit_clip) пробовалась
// 2026-12-10 — шаг стал медленнее (обрезанное идёт по строке на команду DMA, целое — одной командой)
static void dl_tile(uint8_t t, int16_t x, int16_t y)
{
	dl_blit(tile_tab + (uint16_t)t * TE_SIZE, x, y);
}

// Точка экрана -> клетка (Camera::convertScreenToMap оригинала: к точке добавляется -32/2 и 24 на
// каждый этаж, дальше косой пересчёт); 1 — клетка на поле. Клетке принадлежат нижние 16 строк её
// тайла 32x40 — там же рисуется ромб курсора: клетка ровно та же, что в оригинале.
static uint8_t screen_cell(int16_t mx, int16_t my, int16_t *ox, int16_t *oy)
{
	int16_t a = mx - cam_x;                              // (x - y) * 16
	int16_t b = my - cam_y + (int16_t)level * 24 - TILE_W / 2;   // (x + y) * 8
	int16_t x = (a + 2 * b - 32) / 32, y = (2 * b - a) / 32;
	*ox = x; *oy = y;
	return x >= 0 && y >= 0 && x < m_sx && y < m_sy;
}

static void clamp_cam(void)
{
	// Camera::scrollXY: клетка под серединой окна должна быть на поле — иначе камера шаг за шагом
	// возвращается вдоль осей карты (по экрану ось — 2 точки по X на 1 по Y; X — чётный, DMA)
	cam_x &= ~1;
	for (uint8_t i = 0; i < 255; i++) {
		int16_t x, y;
		if (screen_cell(SCREEN_W / 2, VIEW_H / 2, &x, &y)) break;
		if (x < 0) { cam_x -= 2; cam_y--; }
		else if (x >= m_sx) { cam_x += 2; cam_y++; }
		else if (y < 0) { cam_x += 2; cam_y--; }
		else if (y >= m_sy) { cam_x -= 2; cam_y++; }
		else break;                      // (не бывает: на поле — выход выше)
	}
}

// Камера на клетку: она попадает в середину окна
static void center_at(int16_t cx, int16_t cy)
{
	cam_x = 160 - (cx - cy) * 16;
	cam_y = VIEW_H / 2 - ((cx + cy) * 8 - (int16_t)level * 24);
	dl_ok = 0;
	clamp_cam();
}

// Вид — в дисплей-лист (build_range ниже): уровни снизу вверх, ряды Y, внутри ряда X, внутри
// клетки — пол, западная стена, северная стена, объект (порядок художника, Map.cpp:626-966).
// Мировой точке отвечает точка кольца ((X + rb_x) & 511, (Y + rb_y) & 511): при движении камеры
// ничего не переезжает — дорисовываются только въехавшие полосы.

// Номер юнита в клетке + 1 (0 — никого): рамка курсора на юните жёлтая
static uint8_t unit_no(uint8_t z, uint8_t y, uint8_t x)
{
	for (uint8_t i = 0; i < nunits; i++) {
		const runit_t *u = &units[i];
		uint8_t uz = u->z, uy = u->y, ux = u->x;
		if ((u->flags & RU_ALIVE) && uz == z && uy == y && ux == x) return (uint8_t)(i + 1);
	}
	return 0;
}

// Юнит i: части его спрайта по порядку наложения (bsprite.c собрал их в TV_UPD: запись для блита и
// сдвиг от угла клетки) — все, у крупного — только четверть q; идущий обрезан маской клетки
// [cx0, cx1) x [cy0, cy0 + 72)
static void draw_pd(uint8_t i, uint8_t q, uint8_t walking, int16_t px, int16_t py, int16_t cx0, int16_t cx1, int16_t cy0)
{
	uint8_t qq = q, wk = walking;            // параметры сравниваются после вызовов — копии (SDCC 4.5)
	far_t a = FAR(pf_page + 2, TV_UPD) + (uint16_t)i * UPD_SIZE;
	far_t a0 = a;
	uint8_t n = far_byte(a), e[UPD_PART], m = 0xFF;
	if (units[i].flags & RU_BIG) {           // четверть q, за ней башня техники: запись 4 — с частью 3, 5 — с частью 0
		if (qq >= n) return;
		m = qq == 3 ? 4 : qq ? 0xFF : 5;
		if (m >= n) m = 0xFF;
		a += qq * UPD_PART; n = 1;
	}
	for (a++; n; n--, a += UPD_PART) {
		far_read(a, e, UPD_PART);
		int16_t x = px + (int8_t)e[8], y = py + (int8_t)e[9];
		if (!wk) dl_blit(e, x, y);
		// часть целиком вне колонки — мимо (обрезка иначе перебирает её строки впустую)
		else if (x + e[5] < cx1 && x + e[5] + e[7] > cx0) dl_blit_clip(e, x, y, cx0, cx1, cy0, cy0 + 72);
		if (n == 1 && m != 0xFF) { a = a0 + 1 + (uint16_t)(m - 1) * UPD_PART; n = 2; m = 0xFF; }
	}
}

// Маска идущего юнита в клетке (x, y) — Map::drawUnit: 1 — вся колонка клетки, 2 — левая
// половина, 3 — правая, 0 — эта клетка его не рисует. В клетку назначения он входит, из прежней
// выходит; соседние по диагонали (направления 1 и 5) рисуют его целиком.
static const uint8_t wm_dest[8] = { 3, 3, 1, 1, 1, 2, 2, 0 };
static const uint8_t wm_last[8] = { 1, 2, 2, 0, 3, 3, 1, 1 };

static uint8_t walk_mask(uint8_t x, uint8_t y, uint8_t d)
{
	uint8_t lx = wk_lx, ly = wk_ly, dx = wk_dx, dy = wk_dy;   // сравнения — с копиями (SDCC 4.5)
	if (x == dx && y == dy) return wm_dest[d];
	if (x == lx && y == ly) return wm_last[d];
	if (d == 1 && ((dx == x && dy + 1 == y) || (lx + 1 == x && ly == y))) return 1;
	if (d == 5 && ((dx + 1 == x && dy == y) || (lx == x && ly + 1 == y))) return 1;
	return 0;
}

static const uint8_t ym_bit[8] = { 1, 2, 4, 8, 16, 32, 64, 128 };

// Юниты, которых рисует клетка (Map::drawTerrain). После её содержимого (back = 0) — стоящий в
// ней и идущий, если он числится в ней или в клетке «перед» ней (frontPos: (-1,+1), (0,+1),
// (+1,+1), (+1,0), (+1,-1)); сразу после пола (back = 1) — идущий из клеток «за» ней (backPos:
// (0,-1), (-1,-1), (-1,0)). Так идущего между клетками закрывает то, что ближе к зрителю.
// Наборы — биты по (ay + 1) * 3 + ax + 1.
static void draw_units_cell(uint8_t y, uint8_t x, int16_t px, int16_t py, uint8_t back)
{
	uint8_t wu = wk_u;
	uint16_t set = back ? 0x00B : 0x1F4;
	for (uint8_t k = 0; k < rn; k++) {
		uint8_t i = rl[k];
		const runit_t *u = &units[i];
		int8_t ax = (int8_t)(u->x - x), ay = (int8_t)(u->y - y);
		if (i != wu) {
			if (back) continue;
			// крупный (2x2): клетка рисует свою четверть (Map::drawTerrain, part по смещению клетки)
			if ((!ax && !ay) || ((u->flags & RU_BIG) && ax <= 0 && ax >= -1 && ay <= 0 && ay >= -1)) {
				draw_pd(i, (uint8_t)(-ax - ay * 2), 0, px, py, 0, 0, 0);
				if (ufb[i >> 3] & ym_bit[i & 7]) {   // горит (Map.cpp:463-468): огонь поверх, без тени
					uint8_t sh = dl_sh;
					dl_sh = 0;
					dl_blit(sm_te + 4 * TE_SIZE, px, py);
					dl_sh = sh;
				}
			}
			continue;
		}
		if (ax < -1 || ax > 1 || ay < -1 || ay > 1 || !((set >> ((ay + 1) * 3 + ax + 1)) & 1)) continue;
		uint8_t m = walk_mask(x, y, u->dir & 7);
		if (!m) continue;
		draw_pd(i, 0, 1, px + (ax - ay) * 16 + wk_ox, py + (ax + ay) * 8 + wk_oy,
			m == 3 ? px + 16 : px, m == 2 ? px + 16 : px + TILE_W, py - 32);
	}
}

// Стоящий юнит в клетке (x, y) сразу за краем отрезка ряда: спрайт юнита двойной ширины (UnitSprite,
// offXSprite = 16) — предмет в руке и рука прицела выходят за клетку до 16 точек и ложатся в
// прямоугольник [lo, hi], хотя клетка его не задевает. Рисуется только юнит, обрезанный по нему
static void side_unit(uint8_t z, uint8_t y, int16_t x, int16_t px, int16_t py, int16_t lo, int16_t hi)
{
	if (x < 0 || x >= m_sx) return;
	uint8_t wu = wk_u, yy = y, zz = z, xx = (uint8_t)x;   // сравнения — с копиями (SDCC 4.5)
	for (uint8_t k = 0; k < rn; k++) {
		uint8_t i = rl[k];
		const runit_t *u = &units[i];
		uint8_t ux = u->x, uy = u->y;
		if (i == wu || (u->flags & RU_BIG) || ux != xx || uy != yy) continue;
		// тень — его клетки (Map::drawUnit tileShade, :456): её байта тумана в ряду нет
		dl_sh = fog_pg != PG_NONE
			? far_byte(FAR(fog_pg, 0) + (uint16_t)(((uint16_t)zz * m_sy + yy) * m_sx + xx)) >> 4 : 0;
		draw_pd(i, 0, 1, px, py, lo, hi + 1, py - 32);
	}
}

static void ym_set(uint8_t *m, uint8_t y)
{
	if (y < 80) m[y >> 3] |= ym_bit[y & 7];
}

// Разложить в список клетки, чей спрайт (32x40 от угла клетки) задевает мировой прямоугольник
// [lo, hi] x [top, bot]; части с P_Level подняты до 24 точек — берутся и клетки до 24 строк ниже.
// Мировые X и Y клетки — (x - y) * 16 и (x + y) * 8 - z * 24, от камеры не зависят.
static void build_range(int16_t lo, int16_t hi, int16_t top, int16_t bot)
{
	uint8_t wu = wk_u;
	dl_n = 0;
	bot += 24;
	{                                    // кто горит — бит на юнита (bsmoke.c, банк 17)
		uint8_t b[MAX_BUNITS / 8];
		fs_ufb(b);
		memcpy(ufb, b, sizeof b);
	}
	int16_t dlo = (lo - TILE_W + 1 + 15) >> 4, dhi = hi >> 4;   // x - y для краёв полосы
	for (uint8_t z = all_levels ? 0 : level; z <= level; z++) {
		// Какие ряды могут задеть прямоугольник: по X полоса задаёт x - y = d из [dlo, dhi],
		// значит Y = (2y + d) * 8 - z * 24, и из top - 40 < Y <= bot выводятся границы y.
		int16_t b = -(int16_t)z * 24;
		// юниты этажа — один раз на этаж: перебор всех на каждый ряд стоил заметную долю куска
		uint8_t zn = 0, ym[10];             // ym — ряды, где юнит может рисоваться (бит на ряд, до 80)
		memset(ym, 0, sizeof ym);
		for (uint8_t i = 0; i < nunits; i++) {
			const runit_t *u = &units[i];
			if (!(u->flags & RU_ALIVE) || u->z != z) continue;
			zl[zn++] = i;
			uint8_t uy = u->y;            // как отбор ряда ниже: свой ряд, у идущего и крупного — следующий,
			ym_set(ym, uy);               //   у идущего — и прежний
			if (i == wu || (u->flags & RU_BIG)) ym_set(ym, (uint8_t)(uy + 1));
			if (i == wu && uy) ym_set(ym, (uint8_t)(uy - 1));
		}
		int16_t ylo = (top - TILE_H + 1 - 8 * dhi - b + 15) >> 4;
		int16_t yhi = (bot - 8 * dlo - b) >> 4;
		if (ylo < 0) ylo = 0;
		if (yhi >= m_sy) yhi = m_sy - 1;
		// Адрес ряда ведётся сложением: 32-битное умножение на каждый ряд стоило дороже,
		// чем всё остальное в этом цикле вместе взятое.
		uint16_t row_bytes = (uint16_t)m_sx * 4;
		far_t rbase = cells + (uint32_t)(((uint32_t)z * m_sy + ylo) * m_sx) * 4;
		for (int16_t y = ylo; y <= yhi; y++, rbase += row_bytes) {
			int16_t ry = (int16_t)y * 8 - (int16_t)z * 24;   // мировая Y клетки x этого ряда: ry + x*8
			int16_t rx = -(int16_t)y * 16;   // мировая X клетки x этого ряда: rx + x*16
			// Отрезок ряда: из lo-32 < wx <= hi и top-40 < wy <= bot получаем границы x
			int16_t x0 = (lo - TILE_W + 1 - rx + 15) >> 4, x1 = (hi - rx) >> 4;
			int16_t t0 = (top - TILE_H + 1 - ry + 7) >> 3, t1 = (bot - ry) >> 3;
			if (t0 > x0) x0 = t0;
			if (t1 < x1) x1 = t1;
			if (x0 < 0) x0 = 0;
			if (x1 >= m_sx) x1 = m_sx - 1;
			if (x0 > x1) continue;
			far_read(rbase + (uint16_t)x0 * 4, row, (uint16_t)(x1 - x0 + 1) * 4);
			if (fog_pg != PG_NONE)
				far_read(FAR(fog_pg, 0) + (uint16_t)(((uint16_t)z * m_sy + (uint16_t)y) * m_sx + (uint16_t)x0), fogrow, (uint16_t)(x1 - x0 + 1));
			else memset(fogrow, FOG_C, (uint16_t)(x1 - x0 + 1));
			const uint8_t *fp = fogrow;
			// дальше пишем команды в страницу списка — ту, в которой сейчас его конец
			uint8_t old = pg_map3(dl_n >= DL_PAGE_N ? dl_page + 1 : dl_page);
			const uint8_t *p = row;
			int16_t px = rx + x0 * 16, py = ry + x0 * 8;
			// Кого рисовать в этом ряду: юниты ряда и идущий из соседнего — клетка перебирает
			// только их (раньше — всех юнитов на каждую клетку, треть времени шага)
			uint8_t ru = 0, ux0 = 0xFF, ux1 = 0, yb = (uint8_t)y;
			if (ym[yb >> 3] & ym_bit[yb & 7]) for (uint8_t j = 0; j < zn; j++) {
				uint8_t i = zl[j];
				const runit_t *u = &units[i];
				uint8_t uy = u->y, ux = u->x;
				if ((u->flags & RU_ALIVE) && u->z == z && (uy == y || ((i == wu || (u->flags & RU_BIG)) && uy + 1 == y) || (i == wu && uy == y + 1))) {
					rl[ru++] = i;
					if (ux < ux0) ux0 = ux;
					if (ux > ux1) ux1 = ux;
				}
			}
			rn = ru;
			// клетки, которые могут рисовать юнитов ряда: от x - 1 (идущий) до x + 2 (крупный идущий);
			// остальные клетки ряда draw_units_cell не зовут (~700 тактов на клетку впустую)
			uint8_t uw = (uint8_t)(ux1 - ux0 + 3);
			ux0--;
			if (ru) side_unit(z, (uint8_t)y, x0 - 1, px - 16, py - 8, lo, hi);
			// огонь и дым ряда: список отсортирован (этаж, y, x) — первая запись ряда не левее x0
			uint8_t sp = 0, zy = (uint8_t)(z << 4);
			while (sp < sm_n && ((sm[sp][2] & 0xF0) < zy || ((sm[sp][2] & 0xF0) == zy && (sm[sp][1] < (uint8_t)y
			       || (sm[sp][1] == (uint8_t)y && sm[sp][0] < (uint8_t)x0))))) sp++;
			uint8_t cx = cur_cx, cy = cur_cy;       // сравнения байтов — с копиями (SDCC 4.5)
			uint8_t hrow = cur_on && z == level && (uint8_t)y == cy;   // курсор клетки в этом ряду
			for (int16_t x = x0; x <= x1; x++, p += 4, px += 16, py += 8) {
				uint8_t here = hrow && (uint8_t)x == cx;
				// на клетке юнит — рамка мигает жёлтым, пустая клетка — красная (Map.cpp:684-696)
				uint8_t un = here && unit_no(z, (uint8_t)y, (uint8_t)x), cb = 0, cf = 2;
				if (cur_aim) cb = cf = un ? (uint8_t)(5 + (cur_anim >> 1)) : 4;
				else if (un) { cb = cur_anim & 1; cf = (uint8_t)(2 + (cur_anim & 1)); }
				uint8_t fd = *fp++, nu = ru && (uint8_t)((uint8_t)x - ux0) <= uw;
				dl_sh = fd >> 4;         // tileShade: части, юниты, предметы на полу (Map.cpp:647)
				for (uint8_t k = 0; k < 4; k++) {
					uint8_t t = p[k];
					// неразведанная клетка — только дверь, открытая своим битом стены (Map.cpp:730, 744)
					if (t && ((fd & FOG_C) || ((k == 1 || k == 2) && (fd & k) && (far_byte(FAR(pf_page, PF_FLAGS) + t) & 12))))
						dl_tile((uint8_t)(t - 1), px, py - (int16_t)tile_y[t - 1]);   // px — мировая X
					if (k) continue;
					// после пола (Map.cpp:668-721): задняя половина рамки курсора и идущий юнит
					// из клеток «за» этой — до её стен, чтобы стены его закрывали
					if (here) dl_blit(cur_tab + cb * TE_SIZE, px, py);
					if (nu && wu != 0xFF) draw_units_cell((uint8_t)y, (uint8_t)x, px, py, 1);
				}
				// предмет на полу — после объекта клетки, до юнита (Map.cpp:764-770)
				if (fd & FOG_C) for (uint8_t i = 0; i < fl_n; i++) {
					uint8_t fx = fl[i][0], fy = fl[i][1], fz = fl[i][2];
					if (fx == (uint8_t)x && fy == (uint8_t)y && fz == z) dl_blit(fl_te + fl[i][3] * TE_SIZE, px, py);
				}
				// Юнит идёт сразу за своей клеткой: клетки правее и ниже рисуются позже и
				// закрывают его — иначе он виден сквозь стены и закрытые двери.
				if (nu) draw_units_cell((uint8_t)y, (uint8_t)x, px, py, 0);
				// огонь и дым — после юнитов клетки (Map.cpp:883-911), только в разведанной; огонь — без тени
				if (sp < sm_n && sm[sp][0] == (uint8_t)x && sm[sp][1] == (uint8_t)y && (sm[sp][2] & 0xF0) == zy) {
					if (fd & FOG_C) {
						uint8_t sh = dl_sh, f = sm[sp][2] & 15;
						if (!f) dl_sh = 0;
						dl_blit(sm_te + f * TE_SIZE, px, py);
						dl_sh = sh;
					}
					sp++;
				}
				if (here) dl_blit(cur_tab + cf * TE_SIZE, px, py);    // передняя половина
			}
			if (ru) side_unit(z, (uint8_t)y, x1 + 1, px, py, lo, hi);
			pg_map3(old);
		}
	}
	dl_sh = 0;
	for (uint8_t i = 0; i < fx_n; i++) {         // пуля и вспышка (bfx.c) — поверх всего
		uint8_t e[4 + TE_SIZE];
		far_read(FAR(pf_page + 2, TV_FX + 2) + (uint16_t)i * sizeof e, e, sizeof e);
		int16_t x = (int16_t)(e[0] | (e[1] << 8)), y = (int16_t)(e[2] | (e[3] << 8));
		if (x + 40 < lo || x > hi || y + 40 < top || y > bot) continue;
		uint8_t old = pg_map3(dl_n >= DL_PAGE_N ? dl_page + 1 : dl_page);
		dl_blit(e + 4, x, y);
		pg_map3(old);
	}
}

void bv_fx(uint8_t n, int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked
{
	fx_n = n;
	repaint(lo, hi, top, bot);
}

// Список прямоугольника и затенённые кадры для него (банк 41 sh_fill): кэш переполнился — он сброшен,
// список собирается заново (его кадры без места в кэше были бы без тени)
static void build_sh(int16_t lo, int16_t hi, int16_t top, int16_t bot)
{
	build_range(lo, hi, top, bot);
	if (sh_fill()) { build_range(lo, hi, top, bot); sh_fill(); }
}

// Полная сборка: окно камеры с запасом PAD по краям
static void build_list(void)
{
	vx_lo = -cam_x - PAD_X;
	vx_hi = -cam_x + SCREEN_W - 1 + PAD_X;
	vy_lo = -cam_y - PAD_Y;
	vy_hi = -cam_y + VIEW_H - 1 + PAD_Y;
	build_sh(vx_lo, vx_hi, vy_lo, vy_hi);
	dl_ok = 1;
}

// Спрайт стрелки — на её место на экране (мировые + камера)
static void arrow_show(void)
{
	arrow_spr(split_on && ar_on ? ar_x + cam_x : -1, ar_y + cam_y);
	br_show();                           // пузыри дыхания — за камерой (bbreath.c)
}

// Камера в кольце: показать нужное место парой регистров (и холст — разом с ними)
static void show_cam(void)
{
	uint16_t gx = (uint16_t)(rb_x - cam_x) & (RING - 1);
	uint16_t gy = (uint16_t)(rb_y - cam_y - SPLIT_LEAD) & (RING - 1);
	__asm__("di");                       // прерывание берёт холст и смещения одним кадром
	map_gx = gx;
	map_gy = gy;
	map_canvas = vis_pg - SCREEN_PAGE;
	__asm__("ei");
	arrow_show();
}

// Перерисовать кусок вида [lo, hi] x [top, bot] (мировые): в скрытом холсте гасим прямоугольник
// кольца и собираем в него заново все клетки, которые его задевают, а в видимый переносим только
// сам прямоугольник. Гасить приходится потому, что тайлы кладутся прозрачным блитом (BLT1
// пропускает цвет 0) — без гашения под новой картинкой остаётся старая.
static void draw_rect(int16_t lo, int16_t hi, int16_t top, int16_t bot)
{
	tgt_d = vis_pg ^ CANVAS_X;
	ring_fill(lo, hi, top, bot);
	build_sh(lo, hi, top, bot);
	dl_run();
	dma_wait();
	ring_copy(lo, hi, top, bot);
}

// То же внутри нарисованного (курсор клетки, шаг юнита, дверь): за его краем холст — мусор,
// его дорисуют полосы, когда туда приедет камера
static void repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot)
{
	if (!dl_ok || dl_page == PG_NONE) { ui_dirty(0); return; }
	if (lo < vx_lo) lo = vx_lo;
	if (hi > vx_hi) hi = vx_hi;
	if (top < vy_lo) top = vy_lo;
	if (bot > vy_hi) bot = vy_hi;
	if (lo <= hi && top <= bot) draw_rect(lo, hi, top, bot);
}

// Перерисовать клетку (её спрайт 32x40) — столько и трогаем при переезде курсора и шаге юнита.
// Этаж — клетки, не камеры: дверь и юнит внизу, когда смотрим с этажа выше, лежат ниже на 24·dz
static void cell_repaint(uint8_t x, uint8_t y, uint8_t z)
{
	int16_t wx = ((int16_t)x - (int16_t)y) * 16;
	int16_t wy = ((int16_t)x + (int16_t)y) * 8 - (int16_t)z * 24;
	repaint(wx, wx + TILE_W - 1, wy, wy + TILE_H - 1);
}

// Клетка юнита — с полями по 16 точек: спрайт юнита двойной ширины (UnitSprite, offXSprite = 16),
// предмет в руке и рука при прицеливании выходят за клетку
void bv_cell(uint8_t x, uint8_t y, uint8_t z) __banked
{
	int16_t wx = ((int16_t)x - (int16_t)y) * 16;
	int16_t wy = ((int16_t)x + (int16_t)y) * 8 - (int16_t)z * 24;
	repaint(wx - 16, wx + TILE_W + 15, wy, wy + TILE_H - 1);
}

void bv_repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked
{
	repaint(lo, hi, top, bot);
}

// Фаза шага (bwalk.c): у выбранного стрелка — между клетками шага, внутри их прямоугольника.
// Переставить её до перерисовки — тогда arrow_tick не перерисует прежнее и новое место ещё раз
// (а в каждое попадает идущий целиком — фаза стоила три перерисовки)
void bv_walk_repaint(int16_t lo, int16_t hi, int16_t top, int16_t bot) __banked
{
	if (wk_u == sel) {
		int16_t x = 0, y = 0;
		ar_on = arrow_calc(&x, &y);
		ar_x = x; ar_y = y;
	}
	repaint(lo, hi, top, bot);
	arrow_show();
}

// Идущий прошёл середину шага: числится в новой клетке (bwalk.c)
void bv_walk_mid(uint8_t i, uint8_t x, uint8_t y) __banked
{
	units[i].x = x;
	units[i].y = y;
}

static void draw_map(void)
{
	if (!loaded || dl_page == PG_NONE) return;
	if (dl_ok) {
		// Вид уже в холсте: камера ушла за нарисованное — дорисовать въехавшие полосы (с запасом
		// вперёд) по обеим осям; нарисованное держится не больше кольца — дальний край забывается
		int16_t lo = -cam_x, hi = lo + SCREEN_W - 1, top = -cam_y, bot = top + VIEW_H - 1;
		if (lo < vx_lo) {
			draw_rect(lo - STRIP_X, vx_lo - 1, vy_lo, vy_hi);
			vx_lo = lo - STRIP_X;
			if (vx_hi - vx_lo >= KEEP_X) vx_hi = vx_lo + KEEP_X - 1;
		}
		if (hi > vx_hi) {
			draw_rect(vx_hi + 1, hi + STRIP_X, vy_lo, vy_hi);
			vx_hi = hi + STRIP_X;
			if (vx_hi - vx_lo >= KEEP_X) vx_lo = vx_hi - KEEP_X + 1;
		}
		if (top < vy_lo) {
			draw_rect(vx_lo, vx_hi, top - STRIP_Y, vy_lo - 1);
			vy_lo = top - STRIP_Y;
			if (vy_hi - vy_lo >= KEEP_Y) vy_hi = vy_lo + KEEP_Y - 1;
		}
		if (bot > vy_hi) {
			draw_rect(vx_lo, vx_hi, vy_hi + 1, bot + STRIP_Y);
			vy_hi = bot + STRIP_Y;
			if (vy_hi - vy_lo >= KEEP_Y) vy_lo = vy_hi - KEEP_Y + 1;
		}
		show_cam();
		return;
	}
	// начало кольца: середина окна — в столбец и строку 256, швы кольца — за краями окна (иначе шов по
	// мировой x = 0 шёл посреди экрана, и каждая часть у него — по строке на команду DMA: кусок у бойца
	// или двери в центре стоил сотни команд)
	rb_x = (96 + cam_x) & (RING - 1);
	rb_y = (184 + cam_y) & (RING - 1);
	build_list();
	tgt_d = vis_pg ^ CANVAS_X;           // собрать в скрытом холсте — на экране пока прежний вид
	fill_buf();
	dl_run();
	dma_wait();
	vis_pg = tgt_d;                      // показать: холст и смещения сменит прерывание
	show_cam();
}

// Прокрутка как в оригинале (Camera::scrollKey / scrollMouse; Map.h SCROLL_INTERVAL = 15 мс,
// Options::battleScrollSpeed = 8, battleEdgeScroll = SCROLL_AUTO): пока зажата стрелка или мышь у
// края экрана (Camera.h SCROLL_BORDER = 5), камера едет на 8 точек за 15 мс; у края возле угла
// (SCROLL_DIAGONAL_EDGE = 60) — по диагонали, вторая ось вдвое медленнее. Кадр — 20 мс: 32/3
// точки, путь копится в третях точки; по X камера сдвигается на чётное (DMA адресует словами).
static uint8_t sc_acc;                   // накопленный путь, трети точки
static uint16_t sc_fr;                   // кадр прошлого такта

static void scroll_tick(void)
{
	int8_t sx = 0, sy = 0;               // 2 — полный ход, 1 — половина; знак — куда едет карта
	uint8_t k = in_prev_keys;
	int16_t mx = cursor_x, my = cursor_y;
	uint16_t f = frames;
	uint8_t n = (uint8_t)(f - sc_fr);
	sc_fr = f;
	if (k == KEY_LEFT) sx = 2;
	else if (k == KEY_RIGHT) sx = -2;
	else if (k == KEY_UP) sy = 2;
	else if (k == KEY_DOWN) sy = -2;
	else {
		if (mx < 5 || mx >= SCREEN_W - 5) {
			sx = mx < 5 ? 2 : -2;
			sy = my < 60 ? 1 : my > 200 - 60 ? -1 : 0;
		}
		if (my < 5 || my >= 200 - 5) {
			sy = my < 5 ? 2 : -2;
			if (mx < 60 || mx > SCREEN_W - 60) { sx = mx < 60 ? 2 : -2; sy /= 2; }
		}
	}
	if (!sx && !sy) { sc_acc = 0; return; }
	if (n > 3) n = 3;                    // отставшая перерисовка: путь — не больше чем за три кадра
	uint16_t a = sc_acc + (uint16_t)n * 32;
	uint8_t s = (uint8_t)(a / 3) & ~1;
	sc_acc = (uint8_t)(a - s * 3);
	int16_t ox = cam_x, oy = cam_y;
	cam_x += (int16_t)sx * s / 2;
	cam_y += (int16_t)sy * s / 2;
	clamp_cam();
	if (cam_x != ox || cam_y != oy) draw_map();
}

static const uint8_t arrow_bob[8] = { 0, 1, 2, 1, 0, 1, 2, 1 };   // Map.cpp:500 arrowBob
uint8_t bat_still;                       // 1 — стрелка не качается (сверка кадров в сценариях: poke _bat_still 1)
// Стрелка — над головой выбранного бойца: середина клетки, 24 - рост (стоя 22, на колене 14 и
// ещё 2) - высота стрелки, плюс качание (Map.cpp:1185-1198) и высота пола; у идущего — со смещением шага.
static uint8_t arrow_calc(int16_t *px, int16_t *py)
{
	if (sel >= nunits) return 0;
	const runit_t *u = &units[sel];
	if (!(u->flags & RU_ALIVE) || u->z > level) return 0;
	int16_t x = ((int16_t)u->x - u->y) * 16 + 12;
	int16_t y = ((int16_t)u->x + u->y) * 8 - (int16_t)u->z * 24 + ((u->flags & RU_KNEEL) ? -1 : -7)
		+ (bat_still ? 0 : arrow_bob[(frames / 5) & 7])
		+ (int8_t)far_byte(FAR(0x43, 0x3A00) + sel);   // высота пола под ним (bsprite.c tlv, память банка 20)
	if (wk_u == sel) { x += wk_ox; y += wk_oy; }
	*px = x; *py = y;
	return 1;
}

// Сменилось место или фаза качания — переставить спрайт
static void arrow_tick(void)
{
	int16_t x = 0, y = 0;
	uint8_t on = arrow_calc(&x, &y);
	int16_t ox = ar_x, oy = ar_y;
	uint8_t oon = ar_on;                 // сравнения — с копиями (SDCC 4.5)
	if (on == oon && x == ox && y == oy) return;
	ar_on = on; ar_x = x; ar_y = y;
	arrow_show();
}

// Клетка под мышью (окно карты): 1 — на поле
static uint8_t cursor_cell(uint8_t *ox, uint8_t *oy)
{
	int16_t x, y;
	if (cursor_y >= VIEW_H || !screen_cell(cursor_x, cursor_y, &x, &y)) return 0;
	*ox = (uint8_t)x; *oy = (uint8_t)y;
	return 1;
}

void bv_tick(uint8_t s) __banked
{
	if (!loaded) return;
	sel = s;
	scroll_tick();
	// Курсор клетки: рамка вокруг клетки под мышью. Она часть картинки карты (задняя
	// половина под содержимым клетки, передняя поверх), поэтому при переезде на другую
	// клетку перерисовываются только две клетки — прежняя и новая.
	uint8_t cx = 0, cy = 0, on = cursor_cell(&cx, &cy);
	uint8_t ox = cur_cx, oy = cur_cy, oon = cur_on;
	if (on != oon || (on && (cx != ox || cy != oy))) {
		cur_cx = cx; cur_cy = cy; cur_on = on;
		if (oon) cell_repaint(ox, oy, level);
		if (on) cell_repaint(cx, cy, level);
	}
	// такт анимации курсора (100 мс): над юнитом рамка мигает, прицел крутится — перерисовать клетку
	uint8_t an = bat_still ? 0 : (uint8_t)((frames / 5) & 7), oa = cur_anim;
	if (an != oa) {
		cur_anim = an;
		if (on && (cur_aim || unit_no(level, cy, cx))) cell_repaint(cx, cy, level);
	}
	arrow_tick();                        // стрелка над выбранным — после шага и прокрутки
}

// Выстрел и бросок (BattlescapeGame::primaryAction: setCursorType(CT_NONE)): курсор клетки — долой, пока
// идут пуля, вспышка и падение (они без такта вида); следующий такт вернёт его под мышь
void bv_cur_off(void) __banked
{
	if (!cur_on) return;
	cur_on = 0;
	cell_repaint(cur_cx, cur_cy, level);
}

void bv_aim(uint8_t aim) __banked
{
	cur_aim = aim;
	if (cur_on) cell_repaint(cur_cx, cur_cy, level);
}

uint8_t bv_cursor(uint8_t *ox, uint8_t *oy) __banked
{
	return cursor_cell(ox, oy);
}

void bv_open(void) __banked
{
	if (dl_page == PG_NONE) dl_page = pg_alloc(2, 1);   // список вида: две страницы подряд
	if (!vis_pg) vis_pg = CANVAS2_PAGE;  // _DATA при старте — нули
	tgt_d = vis_pg;                      // до первой сборки видимый холст — чёрный, а не
	fill_buf();                          //   остатки прошлого боя
	away = 0;
	split_start();
	// У боя своя палитра: цвета #F0..#FF в ней тёмные, и курсор в них не виден.
	// В оригинале у боя свой цвет курсора (Mod::BATTLESCAPE_CURSOR = 144).
	cursor_color(CURSOR_BATTLESCAPE);
	cur_on = 0;
}

void bv_close(void) __banked
{
	split_stop();
	cur_on = 0;
	cursor_color(CURSOR_GEOSCAPE);       // вернуть цвет курсора геоскейпа
	loaded = 0;
	nunits = 0;
	if (dl_page != PG_NONE) { pg_free(dl_page, 2); dl_page = PG_NONE; }
	dl_ok = 0;
	wk_u = 0xFF;
	ar_on = 0;
}

// Таблицы вида из рабочей страницы (их собрала загрузка миссии, bload.c): вид частей и смещения
// нужны в каждом кадре — дальнее чтение тут не годится. Номер части в клетке — как в MAP
// оригинала: 0 пусто, иначе номер части миссии; рендер берёт tile_tab[t - 1].
uint8_t bv_load(const bvload_t *q) __banked
{
	far_t t = FAR(q->page + 1, 0);
	pf_page = q->page;
	far_read(t + TL_TILES, tile_tab, sizeof tile_tab);
	far_read(t + TL_YOFS, tile_y, sizeof tile_y);
	far_read(t + TL_CURSOR, cur_tab, sizeof cur_tab);
	m_sx = q->sx; m_sy = q->sy; m_sz = q->sz;
	cells = q->cells;
	fog_pg = q->fog;
	us_reset(pf_page);                   // спрайты юнитов — собрать заново (bsprite.c)
	level = 0;                          // камера начинается на земле, как в оригинале
	wk_u = 0xFF;
	ar_on = 0;
	nunits = 0;
	dl_ok = 0;
	center_at(m_sx / 2, m_sy / 2);
	loaded = 1;
	return 1;
}

void bv_sync(uint8_t n) __banked
{
	if (n > MAX_BUNITS) n = MAX_BUNITS;
	nunits = n;
	if (pf_page == PG_NONE || !n) return;
	far_read(FAR(pf_page + 1, TL_RUNITS), units, (uint16_t)n * sizeof(runit_t));
	us_sync(pf_page, n);                         // спрайты по частям — у сменивших позу (bsprite.c)
	far_t t3 = FAR(pf_page + 2, 0);              // предметы на полу (bfx.c)
	uint8_t k = far_byte(t3 + TV_FLOOR);
	if (k > FI_MAX) k = FI_MAX;
	for (uint8_t i = 0; i < k; i++) far_read(t3 + TV_FLOOR + 1 + i * 6, fl[i], 4);
	far_read(t3 + TV_FLTE, fl_te, sizeof fl_te);
	fl_n = k;
	k = far_byte(FAR(pf_page + 1, TL_SMN));      // огонь и дым (bfx.c fl_rebuild)
	if (k > SM_MAX) k = SM_MAX;
	if (k) far_read(FAR(pf_page + 1, TL_SM), sm, (uint16_t)k * 3);
	far_read(FAR(pf_page + 1, TL_SMTE), sm_te, sizeof sm_te);   // и без списка: огонь на горящем юните
	sm_n = k;
}

void bv_tile(uint8_t part) __banked
{
	uint16_t o = (uint16_t)(part - 1) * TE_SIZE;
	far_read(FAR(pf_page + 1, TL_TILES) + o, tile_tab + o, TE_SIZE);
}

void bv_draw(void) __banked
{
	if (away == 2 && (cam_x != aw_x || cam_y != aw_y || level != aw_l || all_levels != aw_a))
		away = 1;                        // камера уехала, пока было окно (листали бойцов) — заново
	if (away == 2) {                     // окно хода: холсты карты оно не трогало — только сплит
		away = 0;
		split_start();
		show_cam();
		draw_map();
		return;
	}
	if (away) {                          // вернулись из окна поверх боя: оно рисовало в строки
		away = 0;                        //   0–199 и в рабочую область ui (200..) основного
		dl_ok = 0;                       //   холста — вид собрать заново, потом вернуть сплит
		draw_map();
		split_start();                   // ставит смещения по умолчанию — вернуть камеру
		show_cam();
		return;
	}
	draw_map();                          // собирает в скрытом холсте и показывает разом
}

void bv_redraw(void) __banked
{
	dl_ok = 0;
}

void bv_suspend(void) __banked
{
	split_stop();                        // окно рисуется в строки 0–199 основного холста —
	away = 1;                            //   без сплита и с ним на экране
}

// Окно поверх боя, сквозь которое видна карта (меню действий): видимый кусок кольца копируется в
// строки 0–143 основного холста, сплит снимается — карта остаётся неподвижной картинкой
static void away_keep(void)
{
	aw_x = cam_x; aw_y = cam_y; aw_l = level; aw_a = all_levels;
	away = 2;
}

void bv_pause(void) __banked
{
	split_stop();
	away_keep();
}

void bv_message(uint8_t on) __banked
{
	if (on) { split_stop(); return; }
	split_start();                           // ставит смещения по умолчанию — вернуть камеру
	show_cam();
}

void bv_snapshot(void) __banked
{
	// копия — в банке 32 (bwalk.c bv_snap_copy): в банке 28 места нет
	bv_snap_copy();
	split_stop();
	away_keep();                             // холсты карты окно не трогает: вернуть — сплитом
}

void bv_center(uint8_t x, uint8_t y) __banked
{
	center_at(x, y);
}

uint8_t bv_level(void) __banked
{
	return level;
}

void bv_set_level(uint8_t l, uint8_t recenter) __banked
{
	level = l;
	dl_ok = 0;
	if (recenter) center_at(m_sx / 2, m_sy / 2);
}

void bv_all_levels(void) __banked
{
	all_levels = !all_levels;
	dl_ok = 0;
}
