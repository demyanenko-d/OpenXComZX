// Генератор наземной миссии: порт BattlescapeGenerator::generateMap (16 §3.2).
//
// Карта собирается из блоков террейна по mapScript, как в оригинале: поле считается в
// модулях 10x10 клеток, команды скрипта занимают модули блоками, потом выбранные блоки
// укладываются в клетки. Данные готовит конвертер (OxzConv/Core/BattleData.cs):
//   TERRAINS   — террейны: скрипт, наборы MCD, блоки (ресурс, размеры, группы);
//   MAPSCRIPTS — скрипты: команды со всеми полями;
//   MCDSET_*   — части набора (16 байт на часть), в SPG;
//   MAPBLK_*   — блок карты (как MAP оригинала), на SD;
//   TILESET_*  — кадры набора, на SD.
//
// Что есть: addBlock, addLine, addCraft, addUFO, digTunnel, fillArea, checkBlock, removeBlock,
// resize, укладка и трансляция номеров частей. Блоки кладутся в клетки в конце скрипта, корабль и
// НЛО — сразу; тоннели сверлятся после укладки (tun_run), как если бы клетки были уже на месте.
#include <stdint.h>
#include <string.h>
#include "pages.h"
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "game.h"
#include "mapgen.h"
#include "dbg.h"
#include <stddef.h>
#include "rules.h"
#include "state.h"

#define MOD_W       10                 // сторона модуля в клетках
#define MAX_MOD     8                  // модулей по стороне (до 80x80 клеток)
#define MAX_PARTS   255                // частей в наборах террейна (номер в клетке — байт)
#define MAX_BLOCKS  64                 // блоков в террейне, которые различает генератор
#define MAX_SETS    16                 // наборов MCD на миссию (террейн + корабль + НЛО)

// Команды скрипта — те же номера, что в конвертере
#define C_ADD_BLOCK 0
#define C_ADD_LINE  1
#define C_ADD_CRAFT 2
#define C_ADD_UFO   3
#define C_DIG_TUNNEL 4
#define C_FILL_AREA 5
#define C_CHECK_BLOCK 6
#define C_REMOVE_BLOCK 7
#define C_RESIZE    8

// Группы блоков (MapBlockType): 0 обычный, 1 посадочная площадка, 2 перекрёсток,
// 3 дорога с севера на юг, 4 дорога с запада на восток, 5 НЛО, 6 корабль
#define G_DEFAULT   0
#define G_LANDING   1
#define G_CROSS     2
#define G_NS        3
#define G_EW        4

typedef struct {
	uint16_t res;                      // ресурс MAPBLK
	uint8_t w, l, sz;                  // размеры в клетках
	uint16_t groups;                   // маска групп (группы до 15: у TFTD ENTRY05–08 — 7..10)
	uint8_t rev;                       // revealedFloors: маска этажей, открытых сразу
} blk_t;
#define BLK_REC 8                      // запись блока в TERRAINS: u16 res, u8 w, l, sz, u16 groups, u8 rev

// Карта сверления (MapDirection): MD_VERTICAL — сверлить на юг, MD_HORIZONTAL — на восток
#define MD_NONE     0
#define MD_VERTICAL 1
#define MD_HORIZONTAL 2
#define MD_BOTH     3
// Тоннель (digTunnel, drillModules :2769-2889): оригинал сверлит клетки сразу, блоки у него уже
// уложены (addBlock -> loadMAP). У нас блоки кладутся в конце скрипта — команда запоминается
// вместе с тем, какие модули были заняты в этот момент, и сверлится после укладки
#define TUN_MAX     4
typedef struct {
	uint8_t level, dir;
	uint8_t rx, ry, rw, rh;            // ширина тоннеля в модуле (rects, по умолчанию 3,3,3,3)
	uint8_t rep[4];                    // MCDReplacements: пол, западная, северная, угол (0 — нет)
	uint8_t occ[MAX_MOD];              // занятые модули: бит x в байте y
} tun_t;

// Состояние генерации — в памяти банка (Win1 занят), см. ram= в build.ps1
typedef struct {
	uint8_t mx, my;                    // размер поля в модулях
	uint8_t sz;                        // этажей
	uint8_t grid[MAX_MOD * MAX_MOD];   // номер блока + 1 в модуле (0 — пусто)
	uint8_t head[MAX_MOD * MAX_MOD];   // 1 — верхний левый угол блока (его и укладываем)
	uint8_t nblk;
	blk_t blk[MAX_BLOCKS];
	uint8_t uses[MAX_BLOCKS];          // сколько раз блок уже поставлен (maxUses)
	uint8_t nsets;
	// Наборов бывает больше восьми: у террейна миссии их до шести, плюс корабль и НЛО
	uint16_t set[MAX_SETS];            // ресурсы MCDSET
	uint8_t setn[MAX_SETS];            // частей в каждом наборе — для трансляции номеров
	uint16_t tset[MAX_SETS];           // ресурсы TILESET
	far_t cells;                       // карта: sx*sy*sz клеток по 4 байта
	uint8_t page;                      // первая страница карты
	uint8_t pages;
	uint16_t sx, sy;                   // размер карты в клетках
	uint8_t label_ok[16];              // успех команд с метками (conditionals)
	uint8_t craft_x, craft_y, craft_w, craft_l;   // где встал корабль отряда (в клетках)
	uint8_t craft_base;                // с какого номера идут части корабля (высадка — внутрь него)
	uint8_t npage;                     // страница узлов маршрутов (bnode_t, mapgen.h)
	uint16_t nnodes;
	uint8_t nseg;                      // блоков с узлами (сегмент узла — как в loadRMP)
	uint8_t drill[MAX_MOD * MAX_MOD];  // карта сверления (_drillMap): MD_* — какие края модуля сверлить
	uint8_t ntun;
	tun_t tun[TUN_MAX];                // digTunnel скрипта — сверлятся после укладки блоков
	uint8_t base;                      // карта обороны базы (generateBaseMap): открыта целиком
} gen_t;

static gen_t __at(0xBC00) G;           // до конца страницы: код банка — до #BBFF
_Static_assert(sizeof(gen_t) <= 0x3FF, "gen_t");
static uint8_t __at(0xBFFF) g_psy;      // длина блока команды в модулях (size: [x, y] — y), 0 — любая (pick_block)
// Память банка при старте не обнуляется, поэтому «есть ли что освобождать» держим
// отдельным признаком в Win1 (_DATA обнуляется): иначе первый же mapgen_free отдавал
// в пул мусорные номера страниц и рушил его (ревизия 2026-09-29).
static uint8_t g_ready;
// Какие корабль и НЛО ставить: номера террейнов из таблицы TERRAINS (#FFFF — не ставить).
// Пока их задаёт вызывающий (отладка), потом — миссия: корабль отряда и тип НЛО.
static uint16_t gen_craft = 0xFFFF, gen_ufo = 0xFFFF;
// Скрипт из развёртывания: у миссии он может быть свой, иначе берётся скрипт террейна
static uint16_t gen_script = 0xFFFF;

// ------------------------------------------------------------------ чтение правил

// Запись террейна в TERRAINS: i16 script, u8 nSets, u8 nBlocks, наборы, блоки
static uint8_t load_terrain(uint16_t idx, int16_t *script)
{
	res_t r;
	if (!res_find(RES_TERRAINS, &r)) return 0;
	uint16_t n = far_word(r.phys);
	if (idx >= n) return 0;
	far_t p = r.phys + far_word(r.phys + 2 + (uint32_t)idx * 2);
	*script = (int16_t)far_word(p);
	G.nsets = far_byte(p + 2);
	G.nblk = far_byte(p + 3);
	if (G.nsets > MAX_SETS) G.nsets = MAX_SETS;
	if (G.nblk > MAX_BLOCKS) G.nblk = MAX_BLOCKS;
	p += 5;                                 // за nBlocks идёт вид террейна (kind)
	for (uint8_t i = 0; i < G.nsets; i++) { G.set[i] = far_word(p); G.tset[i] = far_word(p + 2); p += 4; }
	for (uint8_t i = 0; i < G.nblk; i++) {
		uint8_t b[BLK_REC];
		far_read(p, b, BLK_REC);
		G.blk[i].res = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
		G.blk[i].w = b[2]; G.blk[i].l = b[3]; G.blk[i].sz = b[4];
		G.blk[i].groups = (uint16_t)b[5] | ((uint16_t)b[6] << 8);
		G.blk[i].rev = b[7];
		G.uses[i] = 0;
		p += BLK_REC;
	}
	// размеры наборов нужны, чтобы переводить номер части блока в номер части миссии
	for (uint8_t i = 0; i < G.nsets; i++) {
		res_t rs;
		G.setn[i] = res_find(G.set[i], &rs) ? (uint8_t)rs.a : 0;
	}
	return 1;
}

// ------------------------------------------------------------------ выбор блоков

static uint8_t in_group(uint8_t i, uint8_t g) { return (G.blk[i].groups & ((uint16_t)1 << (g & 15))) != 0; }

// Блок по группам/списку команды: как MapScript::getNextBlock (MapScript.cpp:363-375) — явные номера blocks берутся
// без проверки размера (у T'leth P2/P3 блоки 20x20 при size по умолчанию 1 — раньше отсеивались все, и поле
// добиралось случайными: склепа с целями не было), иначе случайный из группы ровно size (у getRandomMapBlock
// :131-152 — не больше: смена расхода ГСЧ перекроила бы карты всех сценариев боя), с учётом maxUses.
static int16_t pick_block(uint8_t group, const uint8_t *blocks, uint8_t nblocks,
			  const uint8_t *maxuses, uint8_t size)
{
	uint8_t cand[MAX_BLOCKS], n = 0;
	if (nblocks) {
		for (uint8_t i = 0; i < nblocks && n < MAX_BLOCKS; i++) {
			uint8_t b = blocks[i];
			if (b >= G.nblk) continue;
			if (maxuses && maxuses[i] && G.uses[b] >= maxuses[i]) continue;
			cand[n++] = b;
		}
	} else {
		for (uint8_t i = 0; i < G.nblk && n < MAX_BLOCKS; i++) {
			if (!in_group(i, group)) continue;
			if (size && G.blk[i].w != size * MOD_W) continue;
			if (g_psy && G.blk[i].l != g_psy * MOD_W) continue;   // size: [x, y] — у судов TFTD
			cand[n++] = i;
		}
	}
	if (!n) return -1;
	return cand[rng_next() % n];
}

// Свободно ли место под блок size x size модулей в (mx, my)
static uint8_t area_free(uint8_t x, uint8_t y, uint8_t sw, uint8_t sl)
{
	if (x + sw > G.mx || y + sl > G.my) return 0;
	for (uint8_t j = 0; j < sl; j++)
		for (uint8_t i = 0; i < sw; i++)
			if (G.grid[(y + j) * MAX_MOD + x + i]) return 0;
	return 1;
}

// Занять место блоком (в оригинале — addBlock, :2717)
static void put_block(uint8_t x, uint8_t y, uint8_t b)
{
	uint8_t sw = G.blk[b].w / MOD_W, sl = G.blk[b].l / MOD_W;
	if (!sw) sw = 1;
	if (!sl) sl = 1;
	for (uint8_t j = 0; j < sl; j++)
		for (uint8_t i = 0; i < sw; i++) {
			G.grid[(y + j) * MAX_MOD + x + i] = b + 1;
			G.head[(y + j) * MAX_MOD + x + i] = 0;
		}
	G.head[y * MAX_MOD + x] = 1;
	G.uses[b]++;
	// карта сверления (addBlock :2740-2752): южный край — на юг, восточный — на восток, угол — оба
	for (uint8_t i = 0; i < sw; i++) G.drill[(y + sl - 1) * MAX_MOD + x + i] = MD_VERTICAL;
	for (uint8_t j = 0; j < sl; j++) G.drill[(y + j) * MAX_MOD + x + sw - 1] = MD_HORIZONTAL;
	G.drill[(y + sl - 1) * MAX_MOD + x + sw - 1] = MD_BOTH;
}

// Поставить выбранный блок: место ищется под его настоящий размер. Оригинал так и делает
// (MSC_ADDBLOCK -> selectPosition по размерам самого блока), а по размеру из команды выходило,
// что блок в два модуля вставал в один свободный и затирал соседа — в том числе корабль.
static uint8_t place_block(int16_t b, const int16_t *rects, uint8_t nrects);

// Место под блок sw x sl модулей: блок целиком в одном из прямоугольников команды (BattlescapeGenerator::
// selectPosition) и модули свободны. Случайные пробы — как раньше (расход ГСЧ тот же там, где проба и прежде
// годилась), затем подряд в прямоугольниках, и только без них — по полю. Раньше проба могла вылезти за
// прямоугольник, а после неудач годилось любое место поля: T'leth P2/P3 (прямоугольники ровно по блокам
// 20x20) собирался со сдвигом и без половины блоков
static uint8_t fits(uint8_t x, uint8_t y, uint8_t sw, uint8_t sl, const int16_t *rects, uint8_t nrects)
{
	// занятость — квадратом по большей стороне (так было; настоящий sw x sl, как у selectPosition, меняет раскладку
	// отладочной карты всех тестов боя — 14_todo), кроме прямоугольника, куда квадрат не помещается вовсе (у судов
	// TFTD блок 3x2 в [0, 5, 3, 2] поля 7x7 — иначе вторая фаза без половины карты); прямоугольник — настоящим размером
	uint8_t sq = sw > sl ? sw : sl;
	if (!nrects) return area_free(x, y, sq, sq);
	for (; nrects; nrects--, rects += 4) {
		uint8_t rx = (uint8_t)rects[0], ry = (uint8_t)rects[1], rw = (uint8_t)rects[2], rl = (uint8_t)rects[3];
		if (x >= rx && y >= ry && x + sw <= rx + rw && y + sl <= ry + rl)
			return sq > rw || sq > rl ? area_free(x, y, sw, sl) : area_free(x, y, sq, sq);
	}
	return 0;
}

static uint8_t find_place(const int16_t *rects, uint8_t nrects, uint8_t sw, uint8_t sl, uint8_t *ox, uint8_t *oy)
{
	uint8_t tries = 64;
	while (tries--) {
		uint8_t x, y;
		if (nrects) {
			uint8_t k = rng_next() % nrects;
			int16_t rx = rects[k * 4], ry = rects[k * 4 + 1], rw = rects[k * 4 + 2], rl = rects[k * 4 + 3];
			if (rw <= 0) rw = 1;
			if (rl <= 0) rl = 1;
			x = (uint8_t)(rx + rng_next() % rw);
			y = (uint8_t)(ry + rng_next() % rl);
		} else {
			x = rng_next() % G.mx;
			y = rng_next() % G.my;
		}
		if (fits(x, y, sw, sl, rects, nrects)) { *ox = x; *oy = y; return 1; }
	}
	// случайно не нашли — подряд (с прямоугольниками — только внутри них)
	for (uint8_t y = 0; y < G.my; y++)
		for (uint8_t x = 0; x < G.mx; x++)
			if (fits(x, y, sw, sl, rects, nrects)) { *ox = x; *oy = y; return 1; }
	return 0;
}

// ------------------------------------------------------------------ укладка клеток

// Номер части блока (как в MAP оригинала — сквозной по наборам террейна) уже годится:
// наборы миссии идут в том же порядке, поэтому номер остаётся собой. Трансляция нужна
// только когда добавляются наборы корабля и НЛО — это следующий шаг.
// Сдвиг номеров частей в строке клеток (0 — пусто, его не трогаем)
static void shift_row(uint8_t *row, uint16_t len, uint8_t offset)
{
	for (uint16_t i = 0; i < len; i++)
		if (row[i]) row[i] += offset;
}

// offset — сдвиг номеров частей: у блока чужого террейна (корабль, НЛО) его наборы MCD
// добавлены к наборам миссии после основных, как mapDataSetOffset в loadMAP.
// Ряд поверх уже уложенного: пустые части берутся из карты (их оригинал просто не пишет),
// а клетка с любой непустой частью теряет свой объект. Вынесено из lay_res отдельно —
// SDCC 4.5 роняет внутренняя ошибка на таком цикле внутри двух других (CLAUDE.md).
static void merge_row(uint8_t *row, far_t dst, uint16_t len)
{
	uint8_t old[MOD_W * 4 * 4];
	far_read(dst, old, len);
	for (uint16_t i = 0; i < len; i += 4) {
		if (row[i] || row[i + 1] || row[i + 2] || row[i + 3]) old[i + 3] = 0;
		for (uint8_t k = 0; k < 4; k++)
			if (!row[i + k]) row[i + k] = old[i + k];
	}
}

// merge — класть поверх уже уложенного, не затирая пустыми частями: так оригинал грузит
// карты корабля и НЛО поверх посадочной площадки (loadMAP: часть с нулём не пишется вовсе,
// а непустая часть чужого террейна ещё и убирает объект клетки, :1630-1642).
// Узлы маршрутов блока (BattlescapeGenerator::loadRMP, :1694): конвертер дописал их после клеток
// MAPBLK — u8 n и записи по 13 байт: x, y, z (снизу вверх), type, rank, flags, reserved, priority,
// link[5]. Связь 0..250 — номер узла в этом же блоке (+ число узлов до него), 251..255 — особые
// (255 нет связи, 251..254 — край карты): хранятся как #FF00 | v. Узел вне блока — x = #FF,
// остаётся пустышкой, чтобы номера связей не съехали.
static void nodes_add(far_t p, far_t end, uint8_t mx, uint8_t my)
{
	if (G.npage == PG_NONE || p >= end) return;
	uint8_t n = far_byte(p++);
	uint16_t base = G.nnodes;
	for (uint8_t i = 0; i < n && G.nnodes < NODE_MAX; i++, p += 13) {
		uint8_t r[13];
		bnode_t d;
		far_read(p, r, 13);
		d.x = r[0] == 0xFF ? 0xFF : (uint8_t)(mx * MOD_W + r[0]);
		d.y = (uint8_t)(my * MOD_W + r[1]);
		d.z = r[2];
		if (d.z >= G.sz || d.x >= G.sx || d.y >= G.sy) d.x = 0xFF;   // за краем поля
		d.type = r[3]; d.rank = r[4]; d.flags = r[5]; d.reserved = r[6]; d.priority = r[7];
		d.seg = G.nseg; d.pad = 0;
		for (uint8_t j = 0; j < 5; j++) d.link[j] = r[8 + j] <= 250 ? base + r[8 + j] : 0xFF00 | r[8 + j];
		far_write(FAR(G.npage, (uint16_t)G.nnodes * sizeof d), &d, sizeof d);
		G.nnodes++;
	}
	G.nseg++;
}

static void lay_res(uint8_t mx, uint8_t my, uint16_t res, uint8_t offset, uint8_t merge)
{
	res_t r;
	if (!res_find(res, &r)) return;
	uint8_t h[4];
	far_read(r.phys, h, 4);
	uint8_t bx = h[0], by = h[1], bz = h[2];
	uint8_t row[MOD_W * 4 * 4];            // до 4 модулей в ширину
	uint16_t rowlen = (uint16_t)bx * 4;
	if (rowlen > sizeof row) return;
	for (uint8_t z = 0; z < bz && z < G.sz; z++)
		for (uint8_t y = 0; y < by; y++) {
			uint16_t wy = my * MOD_W + y;
			if (wy >= G.sy) break;
			far_read(r.phys + 4 + ((uint32_t)(z * by + y) * bx) * 4, row, rowlen);
			if (offset) shift_row(row, rowlen, offset);
			far_t dst = G.cells + ((uint32_t)(z * G.sy + wy) * G.sx + mx * MOD_W) * 4;
			uint16_t len = rowlen;
			if (mx * MOD_W + bx > G.sx) len = (uint16_t)(G.sx - mx * MOD_W) * 4;
			if (merge) merge_row(row, dst, len);
			far_write(dst, row, len);
		}
	nodes_add(r.phys + 4 + (uint32_t)bx * by * bz * 4, r.phys + r.size, mx, my);
}

static uint8_t place_block(int16_t b, const int16_t *rects, uint8_t nrects)
{
	if (b < 0) return 0;
	uint8_t sw = G.blk[b].w / MOD_W, sl = G.blk[b].l / MOD_W;
	if (!sw) sw = 1;
	if (!sl) sl = 1;
	uint8_t x, y;
	if (!find_place(rects, nrects, sw, sl, &x, &y)) return 0;
	put_block(x, y, (uint8_t)b);
	return 1;
}

static void lay_block(uint8_t mx, uint8_t my, uint8_t b)
{
	lay_res(mx, my, G.blk[b].res, 0, 0);
}

// ------------------------------------------------------------------ корабль, НЛО, тоннели

// Блок чужого террейна (корабль X-COM или НЛО): его наборы MCD добавляются к наборам миссии,
// блок занимает свои модули и больше туда ничего не ставится — так же оригинал держит
// посадочную площадку (BattlescapeGenerator::addCraft/addUFO, :2609-2640).
static uint8_t place_extra(uint16_t terr, const int16_t *rects, uint8_t nrects, uint8_t is_craft)
{
	res_t r;
	if (!res_find(RES_TERRAINS, &r)) return 0;
	uint16_t n = far_word(r.phys);
	if (terr >= n) return 0;
	far_t p = r.phys + far_word(r.phys + 2 + (uint32_t)terr * 2);
	uint8_t nsets = far_byte(p + 2), nblk = far_byte(p + 3);
	if (!nsets || !nblk || G.nsets + nsets > MAX_SETS) return 0;
	p += 5;

	// сдвиг номеров частей — столько их уже занято террейном миссии
	uint8_t base = 0;
	for (uint8_t i = 0; i < G.nsets; i++) base += G.setn[i];
	uint8_t added = 0, parts = 0;
	for (uint8_t i = 0; i < nsets; i++) {
		uint16_t ms = far_word(p + (uint32_t)i * 4), ts = far_word(p + (uint32_t)i * 4 + 2);
		res_t rs;
		uint8_t cnt = res_find(ms, &rs) ? (uint8_t)rs.a : 0;
		if ((uint16_t)base + parts + cnt > 255) return 0;   // номер части в клетке — байт
		G.set[G.nsets + added] = ms;
		G.tset[G.nsets + added] = ts;
		G.setn[G.nsets + added] = cnt;
		parts += cnt;
		added++;
	}
	p += (uint32_t)nsets * 4;

	uint8_t b[BLK_REC];
	far_read(p + (uint32_t)(rng_next() % nblk) * BLK_REC, b, BLK_REC);
	uint16_t res = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
	uint8_t sw = b[2] / MOD_W, sl = b[3] / MOD_W;
	if (!sw) sw = 1;
	if (!sl) sl = 1;
	uint8_t x, y;
	if (!find_place(rects, nrects, sw, sl, &x, &y)) return 0;
	// Земля под кораблём и НЛО: оригинал кладёт в занятые модули блоки группы 1 (посадочная
	// площадка), а карту корабля — поверх (addCraft, :2609-2640 и :2119-2126). Без этого
	// вокруг корпуса оставалась дыра — пустые клетки карты.
	for (uint8_t j = 0; j < sl; j++)
		for (uint8_t i = 0; i < sw; i++) {
			uint8_t mx = x + i, my = y + j;
			if (!G.grid[my * MAX_MOD + mx]) {
				int16_t lz = pick_block(G_LANDING, 0, 0, 0, 1);
				if (lz < 0) lz = pick_block(G_DEFAULT, 0, 0, 0, 1);
				if (lz >= 0) { put_block(mx, my, (uint8_t)lz); lay_block(mx, my, (uint8_t)lz); }
				G.drill[my * MAX_MOD + mx] = MD_NONE;      // площадку addCraft кладёт мимо addBlock
			}
			G.grid[my * MAX_MOD + mx] = 0xFF;        // место занято, дальше кладём сами
			G.head[my * MAX_MOD + mx] = 0;
		}
	lay_res(x, y, res, base, 1);
	G.nsets += added;
	if (is_craft) {                                   // запомнить, куда высаживать отряд
		G.craft_x = x * MOD_W; G.craft_y = y * MOD_W;
		G.craft_w = b[2]; G.craft_l = b[3];
		G.craft_base = base;                      // пол корабля — части от этого номера
	}
	return 1;
}

// ------------------------------------------------------------------ тоннели (drillModules)

// Команда скрипта (MAPSCRIPTS, read_cmd)
typedef struct {
	int16_t type, size, direction, chances, executions, label, ufo, tunnel;
	uint8_t nrects, ngroups, nblocks, nfreqs, nmaxuses, ncond, nrepl;
	int16_t rects[4 * 6];
	uint8_t groups[8], blocks[24], freqs[24], maxuses[24];
	int16_t cond[8];
	int16_t repl[4 * 3];
} cmd_t;

// Блок команды addBlock: size — x | y << 8 (конвертер; одно число — y = 0), длина — через g_psy (отдельной
// функцией: в mapgen_run лишняя переменная стоила SDCC сотни байт)
static int16_t pick_cmd(const cmd_t *c)
{
	g_psy = (uint8_t)(c->size >> 8);
	int16_t b = pick_block(c->ngroups ? c->groups[0] : G_DEFAULT, c->nblocks ? c->blocks : 0,
			       c->nblocks, c->nmaxuses ? c->maxuses : 0, (uint8_t)c->size);
	g_psy = 0;
	return b;
}

// MCD.TU_Walk части миссии p (сквозной номер по наборам): MCDSET — 40 байт на часть, tu — байт 7
static uint8_t part_tu(uint8_t p)
{
	for (uint8_t s = 0; s < G.nsets; s++) {
		if (p < G.setn[s]) {
			res_t r;
			return res_find(G.set[s], &r) ? far_byte(r.phys + (uint32_t)p * 40 + 7) : 255;
		}
		p -= G.setn[s];
	}
	return 255;
}

// Клетка: along — поперёк сверления (x при сверлении на восток), across — вдоль края модуля
static far_t tcell(uint8_t east, uint16_t along, uint16_t across, uint8_t z)
{
	uint16_t x = east ? along : across, y = east ? across : along;
	return G.cells + ((uint32_t)((uint16_t)z * G.sy + y) * G.sx + x) * 4;
}

static uint8_t tun_occ(const tun_t *t, uint8_t x, uint8_t y) { return (t->occ[y] >> x) & 1; }

// Проход из модуля (i, j) в соседний на восток (east) или юг: в последнем ряду модуля — без стены
// поперёк и без объекта (пол — заменой), в первом ряду соседа — без стены и без объектов с ценой
// прохода 0; по бокам тоннеля — стены замены, угол — у соседа, если там стены нет (:2794-2885)
static void tun_drill(const tun_t *t, uint8_t i, uint8_t j, uint8_t east)
{
	uint8_t ws = east ? 1 : 2, ss = east ? 2 : 1;     // слот прорубаемой стены и стен вдоль тоннеля
	uint8_t r0 = east ? t->ry : t->rx, rn = east ? t->rh : t->rw, z = t->level;
	uint16_t a = (uint16_t)(east ? i : j) * MOD_W + MOD_W - 1;
	uint16_t b = (uint16_t)(east ? j : i) * MOD_W, lim = east ? G.sy : G.sx;
	uint8_t c[4];
	for (uint8_t k = r0; k < r0 + rn && b + k < lim; k++) {
		far_t p = tcell(east, a, b + k, z);
		far_read(p, c, 4);
		c[ws] = 0; c[3] = 0;
		if (t->rep[0]) c[0] = t->rep[0];
		far_write(p, c, 4);
		p = tcell(east, a + 1, b + k, z);
		far_read(p, c, 4);
		c[ws] = 0;
		if (c[3] && !part_tu(c[3])) c[3] = 0;
		far_write(p, c, 4);
	}
	if (t->rep[ss]) {
		if (b + r0 < lim) far_write(tcell(east, a, b + r0, z) + ss, &t->rep[ss], 1);
		if (b + r0 + rn < lim) far_write(tcell(east, a, b + r0 + rn, z) + ss, &t->rep[ss], 1);
	}
	if (t->rep[3] && b + r0 < lim) {
		far_t p = tcell(east, a + 1, b + r0, z) + ss;
		if (!far_byte(p)) far_write(p, &t->rep[3], 1);
	}
}

// Запомнить digTunnel: геометрия, замены (номера частей миссии) и занятые сейчас модули
static void tun_add(const cmd_t *c)
{
	if (G.ntun >= TUN_MAX || c->tunnel < 0) return;
	tun_t *t = &G.tun[G.ntun++];
	t->level = (uint8_t)c->tunnel;
	t->dir = (uint8_t)c->direction;
	t->rx = t->ry = t->rw = t->rh = 3;
	if (c->nrects) {
		t->rx = (uint8_t)c->rects[0]; t->ry = (uint8_t)c->rects[1];
		t->rw = (uint8_t)c->rects[2]; t->rh = (uint8_t)c->rects[3];
	}
	memset(t->rep, 0, sizeof t->rep);
	for (uint8_t i = 0; i < c->nrepl; i++) {
		int16_t ty = c->repl[i * 3], s = c->repl[i * 3 + 1], e = c->repl[i * 3 + 2];
		if (ty == 3 || ty < 0 || ty > 4 || s < 0 || e < 0 || s >= G.nsets) continue;   // object — не нужен
		uint16_t p = (uint16_t)e;
		for (uint8_t k = 0; k < (uint8_t)s; k++) p += G.setn[k];
		if (p && p < 256) t->rep[ty == 4 ? 3 : ty] = (uint8_t)p;
	}
	for (uint8_t y = 0; y < MAX_MOD; y++) {
		uint8_t m = 0;
		for (uint8_t x = 0; x < MAX_MOD; x++) {
			// корабль и НЛО (#FF) оригинал кладёт после сверления поверх — их корпус не сверлим
			uint8_t g = G.grid[y * MAX_MOD + x];
			if (g && g != 0xFF) m |= (uint8_t)(1 << x);
		}
		t->occ[y] = m;
	}
}

// Сверлить запомненные тоннели по уложенной карте: между модулями, занятыми на момент команды,
// по краям, которые отметила карта сверления
static void tun_run(void)
{
	for (uint8_t n = 0; n < G.ntun; n++) {
		const tun_t *t = &G.tun[n];
		if (t->level >= G.sz) continue;
		for (uint8_t j = 0; j < G.my; j++)
			for (uint8_t i = 0; i < G.mx; i++) {
				if (!tun_occ(t, i, j)) continue;
				uint8_t d = G.drill[j * MAX_MOD + i];
				if (t->dir != MD_VERTICAL && i + 1 < G.mx && (d & MD_HORIZONTAL) && tun_occ(t, i + 1, j))
					tun_drill(t, i, j, 1);
				if (t->dir != MD_HORIZONTAL && j + 1 < G.my && (d & MD_VERTICAL) && tun_occ(t, i, j + 1))
					tun_drill(t, i, j, 0);
			}
	}
}

// ------------------------------------------------------------------ скрипт


// Список cnt слов с q — в dst (не больше max): словами (wide) или байтами; вернёт адрес за списком
static far_t rd_list(far_t q, uint8_t cnt, uint8_t max, void *dst, uint8_t wide)
{
	uint8_t n = cnt > max ? max : cnt;
	far_t a = q;
	for (uint8_t i = 0; i < n; i++, a += 2) {
		uint16_t v = far_word(a);
		if (wide) ((int16_t *)dst)[i] = (int16_t)v;
		else ((uint8_t *)dst)[i] = (uint8_t)v;
	}
	return q + (uint32_t)cnt * 2;
}

static uint8_t read_cmd(far_t p, cmd_t *c, uint16_t *len)
{
	uint16_t w[16];
	far_read(p, w, sizeof w);
	*len = w[0];
	if (*len < 16) return 0;
	c->type = w[1]; c->size = w[2]; c->direction = w[3]; c->chances = w[4];
	c->executions = w[5]; c->label = w[6]; c->ufo = (int16_t)w[7]; c->tunnel = (int16_t)w[8];
	c->nrects = (uint8_t)w[9]; c->ngroups = (uint8_t)w[10]; c->nblocks = (uint8_t)w[11];
	c->nfreqs = (uint8_t)w[12]; c->nmaxuses = (uint8_t)w[13]; c->ncond = (uint8_t)w[14];
	c->nrepl = (uint8_t)w[15];
	far_t q = p + 32;
	q = rd_list(q, c->nrects * 4, 24, c->rects, 1);
	if (c->nrects > 6) c->nrects = 6;
	q = rd_list(q, c->ngroups, 8, c->groups, 0);
	if (c->ngroups > 8) c->ngroups = 8;
	q = rd_list(q, c->nblocks, 24, c->blocks, 0);
	if (c->nblocks > 24) c->nblocks = 24;
	q = rd_list(q, c->nfreqs, 24, c->freqs, 0);
	if (c->nfreqs > 24) c->nfreqs = 24;
	q = rd_list(q, c->nmaxuses, 24, c->maxuses, 0);
	if (c->nmaxuses > 24) c->nmaxuses = 24;
	q = rd_list(q, c->ncond, 8, c->cond, 1);
	if (c->ncond > 8) c->ncond = 8;
	rd_list(q, c->nrepl * 3, 12, c->repl, 1);        // тройки: тип (0 пол, 1, 2 стены, 4 угол), набор, часть
	if (c->nrepl > 4) c->nrepl = 4;
	return 1;
}

// conditionals: положительный номер — команда с такой меткой должна была удаться,
// отрицательный — провалиться (MapScript::getConditionals)
static uint8_t cond_ok(const cmd_t *c)
{
	for (uint8_t i = 0; i < c->ncond; i++) {
		int16_t v = c->cond[i];
		uint8_t want = v > 0, lab = (uint8_t)(v > 0 ? v : -v);
		if (lab >= 16) continue;
		if (G.label_ok[lab] != want) return 0;
	}
	return 1;
}

// Дорога: линия модулей с севера на юг (или с запада на восток) из блоков групп 3/4,
// пересечения — группа 2 (BattlescapeGenerator::addLine)
static uint8_t add_line(const cmd_t *c)
{
	uint8_t vertical = c->direction == 1 || c->direction == 3;
	uint8_t horizontal = c->direction == 2 || c->direction == 3;
	uint8_t ok = 0;
	if (vertical) {
		uint8_t x = rng_next() % G.mx;
		for (uint8_t y = 0; y < G.my; y++) {
			uint8_t cross = G.grid[y * MAX_MOD + x] != 0;
			int16_t b = pick_block(cross ? G_CROSS : G_NS, 0, 0, 0, 0);
			if (b < 0) continue;
			if (!cross) G.drill[y * MAX_MOD + x] = MD_BOTH;   // addBlock; перекрёсток — замена блока
			G.grid[y * MAX_MOD + x] = (uint8_t)b + 1;
			G.head[y * MAX_MOD + x] = 1;
			G.uses[b]++;
		}
		ok = 1;
	}
	if (horizontal) {
		uint8_t y = rng_next() % G.my;
		for (uint8_t x = 0; x < G.mx; x++) {
			uint8_t cross = G.grid[y * MAX_MOD + x] != 0;
			int16_t b = pick_block(cross ? G_CROSS : G_EW, 0, 0, 0, 0);
			if (b < 0) continue;
			if (!cross) G.drill[y * MAX_MOD + x] = MD_BOTH;
			G.grid[y * MAX_MOD + x] = (uint8_t)b + 1;
			G.head[y * MAX_MOD + x] = 1;
			G.uses[b]++;
		}
		ok = 1;
	}
	return ok;
}

// ------------------------------------------------------------------ база X-COM

// BattlescapeGenerator::generateBaseMap (:2344-2421): модули готовых построек базы b — до скрипта
// (он сверлит проходы между ними и засыпает остальное землёй). Блок модуля — mapName постройки
// (facilities.map_num, номер блока в террейне) + номер модуля по рядам (ангар 2x2 — четыре блока
// подряд); карта сверления — как addBlock по постройке целиком: южный край — на юг, восточный — на
// восток, угол — оба, внутри постройки — нет. Склады (storage) и модули — дальше (26 §5, Э3–Э4)
static void base_map(uint8_t b)
{
	facility_t f[MAX_FACILITIES];
	rtab_t t;
	far_read(FAR(STATE_PAGE, offsetof(state_t, base) + (uint16_t)b * sizeof(base_t) + offsetof(base_t, fac)), f, sizeof f);
	if (!rtab_open(RES_RULE_FACILITIES, &t)) return;
	G.base = 1;
	for (uint8_t i = 0; i < MAX_FACILITIES; i++) {
		if (f[i].type == NONE8 || f[i].days || f[i].type >= t.n) continue;
		uint8_t sz = (uint8_t)rtab_word(&t, f[i].type, offsetof(r_facilities_t, size));
		uint8_t blk = (uint8_t)rtab_word(&t, f[i].type, offsetof(r_facilities_t, map_num));
		uint8_t x0 = f[i].xy & 15, y0 = f[i].xy >> 4, x1 = x0 + sz - 1, y1 = y0 + sz - 1;
		if (!sz || x1 >= G.mx || y1 >= G.my || blk >= G.nblk) continue;
		for (uint8_t y = y0; y <= y1; y++)
			for (uint8_t x = x0; x <= x1; x++, blk++) {
				uint8_t m = y * MAX_MOD + x;
				if (blk >= G.nblk) continue;
				G.grid[m] = blk + 1;
				G.head[m] = 1;
				G.uses[blk]++;
				G.drill[m] = x == x1 ? (y == y1 ? MD_BOTH : MD_HORIZONTAL) : y == y1 ? MD_VERTICAL : MD_NONE;
			}
	}
}

// ------------------------------------------------------------------ точка входа

// Первый террейн нужного вида (1 — корабль X-COM, 2 — НЛО): пока миссии нет, отладка
// берёт первый попавшийся.
uint16_t mapgen_find_kind(uint8_t kind) __banked
{
	return mapgen_kind_nth(kind, 0);
}

// n-я по счёту запись нужного вида: у НЛО карта идёт в том же порядке, что в ufos.rul,
// поэтому тип НЛО прямо даёт номер его карты.
uint16_t mapgen_kind_nth(uint8_t kind, uint8_t n) __banked
{
	res_t r;
	const uint8_t want = kind;   // сравнение байта с параметром SDCC 4.5 портит (CLAUDE.md)
	uint8_t skip = n;
	if (!res_find(RES_TERRAINS, &r)) return 0xFFFF;
	uint16_t total = far_word(r.phys);
	for (uint16_t i = 0; i < total; i++) {
		far_t p = r.phys + far_word(r.phys + 2 + (uint32_t)i * 2);
		// сравнение делаем словами: байтовое SDCC 4.5 собирает так, что checkasm видит
		// свою известную ловушку (CLAUDE.md)
		uint16_t k = far_byte(p + 4) & 3;      // старшие биты — глубина террейна
		if (k == (uint16_t)want) {
			if (!skip) return i;
			skip--;
		}
	}
	return 0xFFFF;
}

// Параметры миссии из развёртывания (DEPLOYS): размер поля, скрипт и список террейнов.
// Возвращает выбранный террейн (#FFFF — в записи их нет, выбирать вызывающему).
uint16_t mapgen_deploy(uint16_t dep, uint8_t *mods, uint8_t *levels) __banked
{
	res_t r;
	if (!res_find(RES_DEPLOYS, &r)) return 0xFFFF;
	uint16_t n = far_word(r.phys);
	if (dep >= n) return 0xFFFF;
	uint8_t d[12];
	far_read(r.phys + 2 + (uint32_t)dep * 12, d, 12);
	uint8_t w = d[0], l = d[1];
	if (w && l) *mods = w > l ? w : l;        // поле у нас квадратное
	if (d[2]) *levels = d[2];
	gen_script = (uint16_t)d[3] | ((uint16_t)d[4] << 8);
	if (!d[5]) return 0xFFFF;
	return d[6 + (rng_next() % d[5])];
}

// Глубина миссии (BattlescapeGenerator::setDepth, :3030-3046): у развёртывания с maxDepth > 0 — его, иначе
// у террейна с maxDepth > 0 — его, иначе 0 (суша). Оригинал берёт случайную между min и max; у нас важно
// лишь «0 или нет» (набор звуков), и ГСЧ боя не трогаем — берём min
uint8_t mapgen_depth(uint16_t dep, uint16_t terr) __banked
{
	res_t r;
	if (dep != 0xFFFF && res_find(RES_DEPLOYS, &r) && dep < far_word(r.phys)) {
		uint8_t b = far_byte(r.phys + 2 + (uint32_t)dep * 12 + 10);
		if (b >> 4) return b & 15;
	}
	if (!res_find(RES_TERRAINS, &r) || terr >= far_word(r.phys)) return 0;
	uint8_t k = far_byte(r.phys + far_word(r.phys + 2 + (uint32_t)terr * 2) + 4);
	return (k >> 4) & 3 ? (k >> 2) & 3 : 0;
}

// revealedFloors собранной карты (BattlescapeGenerator::loadMAP:1645 — клетки блока на этих этажах
// открыты сразу): маска этажей на модуль, out[y * MAX_MOD + x]; вернёт сторону поля в модулях
uint8_t mapgen_reveal(uint8_t *out) __banked
{
	for (uint8_t i = 0; i < MAX_MOD * MAX_MOD; i++) {
		uint8_t b = G.grid[i];
		out[i] = G.base ? 0xFF : b && b <= G.nblk ? G.blk[b - 1].rev : 0;   // база — вся (:2755)
	}
	return G.mx;
}

void mapgen_set_extra(uint16_t craft, uint16_t ufo) __banked
{
	gen_craft = craft;
	gen_ufo = ufo;
}

uint8_t mapgen_run(uint16_t terrain, uint8_t mods, uint8_t levels) __banked
{
	int16_t script = -1;
	mapgen_free();                       // страницы прошлой карты: memset ниже сотрёт их
	memset(&G, 0, sizeof G);             //   номера, и они утекут из пула навсегда
	g_psy = 0;                           // память банка не обнулена: прочие вызовы pick_block длину не ставят
	G.mx = mods > MAX_MOD ? MAX_MOD : mods;
	G.my = G.mx;
	G.sz = levels;
	G.sx = (uint16_t)G.mx * MOD_W;
	G.sy = (uint16_t)G.my * MOD_W;
	if (!load_terrain(terrain, &script)) { dbg_puts("mapgen: no terrain\n"); return 0; }
	// скрипт развёртывания главнее скрипта террейна (BattlescapeGenerator.cpp:590-594); он задан
	// mapgen_deploy этой миссии — сбросить, чтобы не достался следующей (отладочный бой без развёртывания)
	{
		uint16_t ds = gen_script;
		gen_script = 0xFFFF;
		if (ds != 0xFFFF) script = (int16_t)ds;
	}

	// карта: 4 байта на клетку
	uint32_t bytes = (uint32_t)G.sx * G.sy * G.sz * 4;
	G.pages = (uint8_t)((bytes + 16383) / 16384);
	G.page = pg_alloc(G.pages, 1);
	if (G.page == PG_NONE) { dbg_puts("mapgen: no pages\n"); return 0; }
	g_ready = 1;                         // теперь в G есть что освобождать
	G.cells = FAR(G.page, 0);
	for (uint8_t i = 0; i < G.pages; i++) far_fill(FAR(G.page + i, 0), 0, 16384);
	G.npage = pg_alloc(1, 1);            // узлы маршрутов (нет страницы — карта без узлов)
	if ((gen_craft & 0xFF00) == 0x8000) base_map((uint8_t)gen_craft);   // STR_BASE_DEFENSE (:2039-2042)

	// команды скрипта
	res_t r;
	if (script >= 0 && res_find(RES_MAPSCRIPTS, &r)) {
		uint16_t ns = far_word(r.phys);
		if ((uint16_t)script < ns) {
			far_t sp = r.phys + far_word(r.phys + 2 + (uint32_t)script * 2);
			uint16_t ncmd = far_word(sp);
			far_t p = sp + 2;
			for (uint16_t i = 0; i < ncmd; i++) {
				cmd_t c;
				uint16_t len;
				if (!read_cmd(p, &c, &len)) break;
				p += (uint32_t)len * 2;
				if (!cond_ok(&c)) { if (c.label && c.label < 16) G.label_ok[c.label] = 0; continue; }
				if (c.chances < 100 && (int16_t)(rng_next() % 100) >= c.chances) {
					if (c.label && c.label < 16) G.label_ok[c.label] = 0;
					continue;
				}
				uint8_t ok = 0;
				for (int16_t e = 0; e < c.executions; e++) {
					uint8_t x, y;
					int16_t b;
					switch (c.type) {
					case C_ADD_BLOCK:
						b = pick_cmd(&c);
						ok |= place_block(b, c.rects, c.nrects);
						break;
					case C_ADD_LINE:
						ok |= add_line(&c);
						break;
					case C_FILL_AREA:
						for (;;) {
							b = pick_block(c.ngroups ? c.groups[0] : G_DEFAULT, c.nblocks ? c.blocks : 0,
								       c.nblocks, c.nmaxuses ? c.maxuses : 0, 0);
							if (!place_block(b, c.rects, c.nrects)) break;
							ok = 1;
						}
						break;
					case C_CHECK_BLOCK:
						ok = 1;
						break;
					case C_REMOVE_BLOCK:
						for (uint8_t j = 0; j < G.my; j++)
							for (uint8_t k = 0; k < G.mx; k++)
								if (G.grid[j * MAX_MOD + k]) { G.grid[j * MAX_MOD + k] = 0; G.head[j * MAX_MOD + k] = 0; ok = 1; j = G.my; break; }
						break;
					case C_RESIZE:
						// страницы карты уже выделены: поле больше них — запись за чужие страницы.
						// Такое поле не растим (в стандартных данных resize только уменьшает: PLANE — до 5)
						if (c.size > 0 && c.size <= MAX_MOD &&
						    (uint32_t)c.size * c.size * (MOD_W * MOD_W * 4) * G.sz <= (uint32_t)G.pages * 16384) {
							G.mx = G.my = (uint8_t)c.size;
							G.sx = (uint16_t)G.mx * MOD_W;
							G.sy = (uint16_t)G.my * MOD_W;
							ok = 1;
						}
						break;
					case C_ADD_CRAFT:
						// корабль X-COM: его террейн задаётся миссией, здесь — отладочный
						if (gen_craft < 0x8000) ok |= place_extra(gen_craft, c.rects, c.nrects, 1);
						break;
					case C_ADD_UFO:
						// НЛО: террейн назван в самой команде (UFOName), иначе берём заданный
						if (c.ufo >= 0) ok |= place_extra((uint16_t)c.ufo, c.rects, c.nrects, 0);
						else if (gen_ufo != 0xFFFF) ok |= place_extra(gen_ufo, c.rects, c.nrects, 0);
						break;
					case C_DIG_TUNNEL:
						tun_add(&c);
						ok = 1;                              // «this command is fail-proof»
						break;
					default:
						break;
					}
				}
				if (c.label && c.label < 16) G.label_ok[c.label] = ok;
			}
		}
	}

	// незанятые модули добираем обычными блоками — карта должна быть заполнена целиком
	for (uint8_t y = 0; y < G.my; y++)
		for (uint8_t x = 0; x < G.mx; x++) {
			if (G.grid[y * MAX_MOD + x]) continue;
			int16_t b = pick_block(G_DEFAULT, 0, 0, 0, 1);   // в один модуль: сосед занят
			if (b < 0) b = pick_block(G_DEFAULT, 0, 0, 0, 0);
			if (b < 0) continue;
			uint8_t sw = G.blk[b].w / MOD_W, sl = G.blk[b].l / MOD_W;
			if (!sw) sw = 1;
			if (!sl) sl = 1;
			if (!area_free(x, y, sw > sl ? sw : sl, sw > sl ? sw : sl)) continue;
			put_block(x, y, (uint8_t)b);
		}

	// укладка выбранных блоков
	for (uint8_t y = 0; y < G.my; y++)
		for (uint8_t x = 0; x < G.mx; x++) {
			if (!G.head[y * MAX_MOD + x]) continue;
			lay_block(x, y, (uint8_t)(G.grid[y * MAX_MOD + x] - 1));
		}
	tun_run();
	return 1;
}

// Отдать память карты: после боя она никому не нужна, а геоскейпу страницы нужны
// (иначе ему нечем грузить фоны окон и он читает их с карты каждый кадр).
void mapgen_free(void) __banked
{
	if (!g_ready) return;
	g_ready = 0;
	if (G.page != PG_NONE && G.pages) pg_free(G.page, G.pages);
	if (G.npage != PG_NONE) pg_free(G.npage, 1);
	G.npage = PG_NONE;
	G.nnodes = 0;
	G.page = PG_NONE;
	G.pages = 0;
	G.cells = 0;
}

// Где встал корабль отряда (в клетках): 0 в ширине — корабля на карте нет.
// base — с какого номера идут его части: по полу из них видно, где внутри корабля стоять
// отряду (в оригинале места высадки задают узлы RMP его карты — их мы ещё не грузим).
void mapgen_craft(uint8_t *x, uint8_t *y, uint8_t *w, uint8_t *l, uint8_t *base) __banked
{
	*base = G.craft_base;
	*x = G.craft_x; *y = G.craft_y; *w = G.craft_w; *l = G.craft_l;
}

// Какие части реально попали на карту: по биту на часть (256 бит). Экран боя грузит
// тайлсеты только тех наборов, чьи части используются, — иначе на пустые наборы уходит
// память, которой потом не хватает кораблю и НЛО.
void mapgen_used(uint8_t *mask) __banked
{
	// отметки по номеру части, в биты — в конце: сдвиг на переменное число бит на каждый байт карты
	// (у SDCC — цикл) стоил ~14 кадров на входе в бой (2026-12-10)
	uint8_t seen[256], row[80 * 4];
	memset(seen, 0, sizeof seen);
	for (uint8_t z = 0; z < G.sz; z++)
		for (uint16_t y = 0; y < G.sy; y++) {
			uint16_t len = G.sx * 4;
			if (len > sizeof row) len = sizeof row;
			far_read(G.cells + ((uint32_t)(z * G.sy + y) * G.sx) * 4, row, len);
			const uint8_t *p = row;
			uint8_t *sn = seen;               // по клетке за проход, счётчик байтом (16-битный и индекс
			for (uint8_t x = (uint8_t)(len >> 2); x; x--, p += 4) {   //   от кадра стека — вдвое дольше)
				sn[p[0]] = 1; sn[p[1]] = 1; sn[p[2]] = 1; sn[p[3]] = 1;
			}
		}
	memset(mask, 0, 32);
	for (uint16_t k = 1; k < 256; k++)
		if (seen[k]) mask[k >> 3] |= (uint8_t)(1 << (k & 7));
}

uint16_t mapgen_sx(void) __banked { return G.sx; }
uint16_t mapgen_nodes(far_t *where) __banked { *where = FAR(G.npage, 0); return G.npage == PG_NONE ? 0 : G.nnodes; }
uint16_t mapgen_sy(void) __banked { return G.sy; }
uint8_t mapgen_sz(void) __banked { return G.sz; }
far_t mapgen_cells(void) __banked { return G.cells; }
// Наборы миссии: MCDSET (части) и TILESET (кадры) по порядку — из них экран боя собирает
// таблицу частей и загружает тайлсеты в страницы.
uint8_t mapgen_sets(uint16_t *set, uint16_t *tset, uint8_t *count) __banked
{
	for (uint8_t i = 0; i < G.nsets; i++) { set[i] = G.set[i]; tset[i] = G.tset[i]; }
	*count = G.nsets;
	return G.nsets;
}
