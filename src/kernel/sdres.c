// Ресурсы с SD (банк 12): пакеты, не вшитые в SPG, — BACK.PAK (фоны окон BACKnn.SCR),
// UFOP.PAK (картинки Уфопедии: TFTD 7 МБ), ITEMS.PAK (BIGOBS, куклы брони) и CUTS.PAK
// (слайды заставок), BATUI.PAK (фон и кнопки боя — экран инвентаря). При
// первом запросе: том FAT, файлы OXZ/<игра>/*.PAK, каталоги пакетов — в страницу
// пула. Ресурс читается целиком в один из слотов пула (4 страницы = 64 КБ, картинка
// 320x200) и остаётся там, пока слот не понадобится другому: вытесняется давно не
// запрошенный (фон окна перерисовывается из ресурса на каждом restore, поэтому
// фоны открытых окон должны оставаться в памяти). res_find (res.c) спрашивает
// сюда, если во вшитых пакетах нет.
#include <stdint.h>
#include <string.h>
#include "pages.h"
#include "far.h"
#include "res.h"
#include "fat.h"
#include "music.h"
#include "dbg.h"

#define SLOT_PAGES 4
#define NSLOTS     6
#define NPACKS     9

static const char *const pack_name[2][NPACKS] = {
	{ "OXZ/UFO/BACK.PAK", "OXZ/UFO/UFOP.PAK", "OXZ/UFO/ITEMS.PAK", "OXZ/UFO/CUTS.PAK", "OXZ/UFO/BATUI.PAK", "OXZ/UFO/BATTLE.PAK", "OXZ/UFO/MAPS.PAK", "OXZ/UFO/TILES.PAK", "OXZ/UFO/UNITS.PAK" },
	{ "OXZ/TFTD/BACK.PAK", "OXZ/TFTD/UFOP.PAK", "OXZ/TFTD/ITEMS.PAK", "OXZ/TFTD/CUTS.PAK", "OXZ/TFTD/BATUI.PAK", "OXZ/TFTD/BATTLE.PAK", "OXZ/TFTD/MAPS.PAK", "OXZ/TFTD/TILES.PAK", "OXZ/TFTD/UNITS.PAK" },
};

// Состояние — в памяти банка: описатели восьми пакетов и шести слотов в Win1 уже не
// помещались (Win1 забит доверху). Память банка не обнуляется — чистим в packs_open.
typedef struct {
	fat_file_t pk[NPACKS];
	uint16_t pk_n[NPACKS];          // ресурсов в каталоге (0 — пакета нет)
	uint16_t idx_off[NPACKS];       // смещение каталога пакета в страницах idx_page, в записях
	uint8_t slot_page[NSLOTS];
	uint16_t slot_id[NSLOTS];       // 0 — слот пуст
	uint16_t slot_use[NSLOTS];      // номер последнего запроса (для вытеснения)
	res_t slot_res[NSLOTS];
	uint16_t use_clock;
	uint8_t idx_page, nslots;
	uint8_t grow;                   // 1 — после sdres_flush: слоты дозаводить по одному на промах
	uint16_t id_lo[NPACKS], id_hi[NPACKS];   // номера ресурсов пакета: меньший и больший (поиск — мимо чужих)
	uint16_t c_id;                  // последняя найденная запись каталога (sdres_size и следом sdres_load)
	uint8_t c_p, c_e[16];
} sdst_t;
static sdst_t __at(0xBB00) S;
#define pk        S.pk
#define pk_n      S.pk_n
#define idx_off   S.idx_off
#define idx_page  S.idx_page
#define nslots    S.nslots
#define slot_page S.slot_page
#define slot_id   S.slot_id
#define slot_use  S.slot_use
#define slot_res  S.slot_res
#define use_clock S.use_clock
#define grow      S.grow
uint8_t sd_state;                      // 0 — не открывали, 1 — есть, 2 — нет (карты/файлов)

// Каталоги пакетов лежат подряд в двух страницах пула: смещение каждого — idx_off, размер
// по факту (в MAPS.PAK 282 блока, прежние 127 записей на пакет уже не годились).
#define IDX_PAGES 2
#define IDX_MAX   2000

// Завести (дозавести) слоты кэша: по SLOT_PAGES страниц на слот, сколько дадут. Зовётся и тогда,
// когда слотов нет вовсе (sdres_flush до первого запроса) — их надо завести при первом же запросе,
// иначе slot_page[] остаётся PG_NONE, а чтение уходит по адресу #3FC000 — в запретные
// страницы #F0-#FF (загрузчики, TS-BIOS, vDOS), до 64 КБ за раз.
static uint8_t slots_open(void)
{
	for (; nslots < NSLOTS; nslots++) {
		uint8_t p = pg_alloc(SLOT_PAGES, SLOT_PAGES);
		if (p == PG_NONE) break;
		slot_page[nslots] = p;
		slot_id[nslots] = 0;
	}
	return nslots != 0;
}

static uint8_t packs_open(void)
{
	uint8_t any = 0;
	memset(&S, 0, sizeof S);
	idx_page = PG_NONE;
	if (fat_mount()) { dbg_puts("sd: no FAT volume\n"); return 0; }
	idx_page = pg_alloc(IDX_PAGES, 1);
	if (idx_page == PG_NONE) return 0;
	if (!slots_open()) return 0;
	uint32_t idx_pos = 0;
	for (uint8_t p = 0; p < NPACKS; p++) {
		far_t idx = FAR(idx_page, 0) + idx_pos;
		if (fat_open(pack_name[res_game() == 2][p], &pk[p])) continue;
		if (fat_read(&pk[p], 0, idx, 16)) continue;
		uint16_t n = far_word(idx + 6);
		if (n > IDX_MAX) n = IDX_MAX;
		if ((idx_pos + 16 + (uint32_t)n * 16) > (uint32_t)IDX_PAGES * 16384) { dbg_puts("sd: index overflow\n"); break; }
		if (fat_read(&pk[p], 16, idx + 16, (uint32_t)n * 16)) continue;
		pk_n[p] = n;
		idx_off[p] = (uint16_t)(idx_pos >> 4);   // в записях по 16 байт
		S.id_lo[p] = 0xFFFF;                     // id_hi — 0 после memset
		for (uint16_t i = 0; i < n; i++) {       // разброс номеров — для поиска (cat_find)
			uint16_t v = far_word(idx + 16 + (uint32_t)i * 16);
			if (v < S.id_lo[p]) S.id_lo[p] = v;
			if (v > S.id_hi[p]) S.id_hi[p] = v;
		}
		idx_pos += 16 + (uint32_t)n * 16;
		any = 1;
		dbg_puts("sd: ");
		dbg_puts(pack_name[res_game() == 2][p]);
		dbg_puts(" ");
		dbg_dec(n);
		dbg_puts("\n");
	}
	return any;
}

// Отдать страницы кэша слотов обратно в пул: перед боем они нужнее под наборы тайлов
// миссии (каждый слот — 4 страницы, всего до 24). Первый слот остаётся: с геоскейпа в пуле
// меньше места (атлас глифов, подписи глобуса, сохранения в памяти), и после наборов тайлов
// четырёх страниц подряд уже не находилось — панель боя (ICONS с карты) не рисовалась
// (findings_log 2026-10-25). Остальные слоты дозаводятся по одному на промах, когда пул даст.
void sdres_flush(void) __banked
{
	if (sd_state != 1) return;           // до packs_open в S лежит мусор из памяти банка
	for (uint8_t s = 1; s < nslots; s++) {
		if (slot_page[s] != PG_NONE) pg_free(slot_page[s], SLOT_PAGES);
		slot_page[s] = PG_NONE;
		slot_id[s] = 0;
	}
	if (nslots > 1) nslots = 1;
	grow = 1;
}

// Запись каталога ресурса id (16 байт в e), пакет — в *pp; 0 — нет. Адрес записи растёт сложением и
// читается только номер: прежний перебор (16 байт и 32-битное умножение на запись) по каталогам всех
// пакетов стоил больше десятка кадров на ресурс — вход в бой искал их десятки раз (2026-12-10)
static uint8_t cat_find(uint16_t id, uint8_t *e, uint8_t *pp)
{
	if (!sd_state) sd_state = packs_open() ? 1 : 2;
	if (sd_state != 1 || !id) return 0;
	const uint16_t want = id;   // сравнение с параметром SDCC 4.5 портит (CLAUDE.md)
	if (S.c_id == want) { memcpy(e, S.c_e, 16); *pp = S.c_p; return 1; }
	for (uint8_t p = 0; p < NPACKS; p++) {
		if (want < S.id_lo[p] || want > S.id_hi[p]) continue;
		far_t a = FAR(idx_page, 0) + ((uint32_t)idx_off[p] + 1) * 16;
		for (uint16_t i = pk_n[p]; i; i--, a += 16) {
			if (far_word(a) != want) continue;
			far_read(a, e, 16);
			*pp = p;
			S.c_id = want; S.c_p = p; memcpy(S.c_e, e, 16);
			return 1;
		}
	}
	return 0;
}

static void ent_res(const uint8_t *e, res_t *r, far_t phys, uint32_t size)
{
	r->type = e[2];
	r->phys = phys;
	r->size = size;
	r->a = e[10] | (e[11] << 8);
	r->b = e[12] | (e[13] << 8);
	r->c = e[14] | (e[15] << 8);
}

#define ENT_OFF(e)  ((uint32_t)((e)[4] | ((e)[5] << 8)) << 9)
#define ENT_SIZE(e) ((e)[6] | ((uint32_t)(e)[7] << 8) | ((uint32_t)(e)[8] << 16) | ((uint32_t)(e)[9] << 24))

// Размер ресурса, не загружая его: нужно, чтобы выделить под него страницы (sdres_load).
// 0 — ресурса нет.
uint32_t sdres_size(uint16_t id) __banked
{
	uint8_t e[16], p;
	return cat_find(id, e, &p) ? ENT_SIZE(e) : 0;
}

// Ресурс целиком в свои страницы, минуя кэш слотов: наборы тайлов миссии занимают десятки
// страниц и должны лежать до конца боя (16 §2.4). Страницы выделяет вызывающий (pg_alloc),
// page — первая из них; возвращает 1 и заполняет r, как sdres_find.
uint8_t sdres_load(uint16_t id, uint8_t page, res_t *r) __banked
{
	uint8_t e[16], p;
	if (!cat_find(id, e, &p)) return 0;
	uint32_t size = ENT_SIZE(e);
	mus_fill();                          // долгое чтение: кольцо музыки не должно опустеть
	if (fat_read(&pk[p], ENT_OFF(e), FAR(page, 0), size)) return 0;
	mus_fill();
	ent_res(e, r, FAR(page, 0), size);
	return 1;
}

uint8_t sdres_find(uint16_t id, res_t *r) __banked
{
	uint8_t e[16], p;
	if (!sd_state) sd_state = packs_open() ? 1 : 2;
	if (sd_state != 1 || !id) return 0;
	if (!nslots && !slots_open()) return 0;
	use_clock++;
	for (uint8_t s = 0; s < nslots; s++)
		if (slot_id[s] == id) { slot_use[s] = use_clock; *r = slot_res[s]; return 1; }
	if (!cat_find(id, e, &p)) return 0;
	uint32_t size = ENT_SIZE(e);
	if (size > (uint32_t)SLOT_PAGES * 16384) return 0;
	uint8_t s = 0;                           // слот: пустой или давно не запрошенный
	for (uint8_t k = 1; k < nslots; k++)
		if (!slot_id[s]) break;
		else if (!slot_id[k] || (uint16_t)(use_clock - slot_use[k]) > (uint16_t)(use_clock - slot_use[s])) s = k;
	// Свободных нет — после sdres_flush сперва ещё слот, если пул даст: лениво, по одному
	// на промах, иначе запрос в загрузке боя забирал бы страницы, нужные листам пришельцев
	if (slot_id[s] && grow) {
		uint8_t pg = pg_alloc(SLOT_PAGES, SLOT_PAGES);
		if (pg != PG_NONE) { slot_page[nslots] = pg; s = nslots++; }
		grow = nslots < NSLOTS;
	}
	slot_id[s] = 0;
	mus_fill();                              // долгое чтение: кольцо не должно опустеть (20 §8.2)
	if (fat_read(&pk[p], ENT_OFF(e), FAR(slot_page[s], 0), size)) return 0;
	mus_fill();
	ent_res(e, r, FAR(slot_page[s], 0), size);
	slot_id[s] = id;
	slot_use[s] = use_clock;
	slot_res[s] = *r;
	return 1;
}

// GEO.PAK вшит в SPG (страницы pack_page[GEO_PACK]..), но в бою не нужен: бой берёт его страницы под
// наборы тайлов и листы спрайтов (loader.c bpg_alloc), а после боя пакет перечитывается с карты
// (OXZ/<игра>/GEO.PAK, тот же файл) на те же страницы как есть. 1 — прочитан
extern const uint8_t pack_page[];
uint8_t sd_geo_reload(void) __banked
{
	fat_file_t f;
	if (!sd_state) sd_state = packs_open() ? 1 : 2;
	if (!fat_ok || fat_open(res_game() == 2 ? "OXZ/TFTD/GEO.PAK" : "OXZ/UFO/GEO.PAK", &f)) return 0;
	mus_fill();
	uint8_t r = !fat_read(&f, 0, FAR(pack_page[GEO_PACK], 0), f.size);
	mus_fill();
	if (r) pack_count = GEO_PACK + 1;
	return r;
}
