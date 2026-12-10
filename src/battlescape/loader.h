// Графика миссии: тайлсеты наборов, таблица частей и листы спрайтов (loader.c, банк 30).
// Банк экрана боя (28) забит отрисовкой, поэтому загрузка живёт отдельно, а результат
// кладётся в дальнюю память — оттуда экран боя забирает его к себе одним far_read.
#ifndef BAT_LOADER_H
#define BAT_LOADER_H

#include <stdint.h>
#include "far.h"

#define TE_SIZE   8            // байт на кадр в таблице «готово для блита» (17 §2)
#define TL_SETS   16           // наборов MCD на миссию (как MAX_SETS у генератора)

// Таблицы графики миссии лежат во ВТОРОЙ рабочей странице (первая занята поиском пути,
// раскладка обеих — pathfind.h). Экран боя переносит их оттуда к себе в банк.
#define TL_TILES  0            // 256 строк по TE_SIZE — вид частей для блита
#define TL_YOFS   2048         // 256 байт — вертикальное смещение части (MCD.P_Level)
#define TL_SHEET  2304         // до 232 кадров листа спрайтов (1856 байт, до #1040): лист бойца
                               // с ходьбой; кадры ходьбы (40..) бой читает отсюда при сборке вида
#define TL_ARROW  4160         // стрелка над выбранным бойцом: 9 строк по 10 байт (источник DMA)
#define TL_ARROWE 4256         //   её запись для блита (TE_SIZE)
#define TL_CURSOR 4264         // 9 кадров курсора клетки: рамка и прицел (TE_SIZE каждый, до #10F0)
#define TL_UDIDX  4608         // 256 байт: часть «створка в движении» -> номер типа двери НЛО
#define TL_UDFR   4864         // кадры 1..7 створок по типам дверей НЛО: TL_UDMAX x 7 x TE_SIZE
#define TL_UDMAX  24
#define TL_UNITS  6208         // отряд в виде unit_t (units.h), MAX_UNITS записей по 48 байт (до #1A80)
#define TL_RUNITS 6848         // юниты для вида: runit_t (bview.h), MAX_BUNITS по 8 байт (до #1C00)
// Собранные кадры юнитов по броне (UNITS.PAK ASHEET_*, конвертер собирает их как UnitSprite):
// лист s (1..ASH_MAX) — ASH_N записей с (s - 1) * ASH_N. Броня 1x1: 0..7 стоя по направлению,
// 8 + d*8 + фаза — ходьба, 72 + d — на колене, ASH_FALL + фаза — падение (UnitDieBState, первые
// ASH_DIE из deathFrames); 2x2: d*4 + четверть (стоя; ходьбы пока нет).
#define TL_ASH    7168
#define ASH_N     83
#define ASH_FALL  80
#define ASH_DIE   3
#define ASH_MAX   6            // до #2B90
// Кадр падающего юнита (bdie.c): одна запись за листами — «лист» ASH_MAX + 1, направление 0; вид
// рисует падающего как юнит с собранным листом, кадр туда кладёт bdie.c (до #2B98)
#define TL_ADIE   (TL_ASH + ASH_MAX * ASH_N * TE_SIZE)
#define ASH_VFALL (ASH_MAX + 1)
#define TL_BIGW   11264        // 256 байт: MCD.Big_Wall части по номеру (Pathfinding::bigWallTypes)
#define TL_BITEMS 11520        // предметы боя: bitem_t (bitems.h), BI_MAX по 10 байт (до #3700)
#define TL_XDIE   14080        // 3 кадра падения бойца X-COM (лист по частям, кадры 264..266 ресурса:
                               //   UnitSprite::drawRoutine0 die; конвертер BattleData.cs)
// Оружие в руках (UnitSprite::setBattleUnit, sortRifles): у юнита i — два байта слотов кадров
// предмета (правая, левая): 0 — пусто или встроенное (isFixed), иначе номер слота + 1, бит 7 —
// двуручное; кадры предметов HANDOB по слотам — по 8 направлений (TL_HAND), пиксели — в своей
// странице (номер — TL_HANDPG), её заводит bload.c, заполняет bitems.c
#define TL_UHS    14112        // MAX_BUNITS x 2 байта: слоты предметов в руках (до #3740)
// Листы юнитов для сборки по частям (bsprite.c): запись s (0 — лист бойца X-COM, 1..ASH_MAX —
// листы TL_ASH) — процедура drawingRoutine, страница листа частей UNIT_* (PG_NONE — рисовать
// собранным листом ASHEET), флаги SHI_*, резерв
#define TL_SHI    14192        // (ASH_MAX + 1) x 4 (до #376C)
#define SHI_FEMALE 1           // торс — женский (forcedTorso 2: TORSO_ALWAYS_FEMALE)
#define SHI_XCOM   2           // лист бойца X-COM (bload.c): торс — кадры 24.., колено — 32..
// Огонь и дым на виду (bfx.c из bsmoke.c, вид рисует после юнитов клетки, Map.cpp:883-911): кадры SMOKE.PCK
// (0 — огонь, 1..3 — дым smokeOffset + 0..2: кадры у нас не бегут), число клеток и записи x, y,
// z << 4 | кадр (кадр 0 — огонь: без тени)
#define TL_SMTE   14224        // SM_FR x TE_SIZE
#define SM_FR     5            // огонь, три кадра дыма, огонь на юните (SMOKE.PCK 4 — Map.cpp:463-468)
#define TL_SMN    14304
#define TL_SM     14305        // SM_MAX x 3
#define SM_MAX    72
                               // 14560..15423 свободно
// Руки бойца X-COM, держащие предмет: кадры листа 232..263 (вид их больше не читает — bsprite.c
// берёт кадры из листа сам)
#define TL_HARMS  15424        // 32 кадра рук с оружием (TE_SIZE)
#define TL_HANDPG 15704        // страница пикселей кадров предметов (PG_NONE — нет)
#define TL_ADEP   15706        // 2 байта: развёртывание пришельцев (deploy.c) — их предметы (bequip.c)
#define TL_ANUM   15708        // пришельцев и мирных в TV_AUNITS
#define TL_HAND   15712        // кадры предметов: слот s, направление d — запись s * 8 + d (до #4000)
#define HAND_MAX  10

// Третья рабочая страница — части миссии для выстрелов и разрушений (по номеру части):
#define TV_LOFT   0            // 12 байт: MCD.LOFT — маска LOFTEMPS на каждые 2 вокселя высоты
#define TV_PROPS  3072         // 12 байт: armor, heBlock, dieMcd (часть миссии, 0 — нет), flammable,
#define TV_PSIZE  12           //   footstep, heType, heStrength, smokeBlockage, fuel, lightSource,
                               //   targetType, tuFly (до #1800)
// Выстрел на экране (bfx.c): спрайты поверх вида — число (байт) и записи с TV_FX + 2: мировые x, y
// и запись для блита (12 байт); кадры частиц пуль по типам (ключ — первый кадр BULLETS, 35 частиц
// и 35 теней) и вспышек попадания (ключ — hitAnimation, 10 кадров SMOKE.PCK); пиксели — в своей
// странице (номер — TV_FXPG, её заводит bload.c)
#define TV_FX     6144
#define FX_MAX    72
#define TV_FXB    7040         // FXB_MAX x (2 + 70 x TE_SIZE)
#define FXB_MAX   4
#define TV_FXH    9344         // FXH_MAX x (2 + 10 x TE_SIZE)
#define FXH_MAX   4
#define TV_FXPG   9728
#define TV_FXPOS  9730         // 2 байта: занято в странице TV_FXPG (дальше — кадры предметов на полу)
// Предметы на полу (Tile::getTopItemSprite: кадр FLOOROB самого тяжёлого в клетке; Map::drawTerrain
// рисует его после объекта клетки): число и записи x, y, z, слот кадра, предмет (2 байта); кадры
// по слотам (TE_SIZE) и их ключи — номер кадра FLOOROB
#define TV_FLOOR  9792
#define FI_MAX    24
#define TV_FLTE   9952
#define FL_MAX    12
#define TV_FLKEY  10048
#define TV_FLN    10072
// Пришельцы и мирные от расстановки (deploy.c): unit_t, до TL_AMAX записей (до #2F80); вторая
// страница полна — было 28 мест, террор TFTD (22 пришельца и до 16 мирных) не помещался
#define TV_AUNITS 10240
#define TL_AMAX   40
#define TV_TYPE   12288        // 256 байт: слот части в клетке (MCD.Tile_Type: 0 пол, 1 западная стена,
                               //   2 северная, 3 объект) — куда класть Die_MCD (bexpl.c detonate)
// Спрайт юнита по частям (bsprite.c собирает, вид рисует): у юнита i — запись UPD_SIZE байт: число
// частей, затем части по порядку наложения — запись для блита (TE_SIZE) и сдвиг dx, dy (int8) от
// угла клетки; у крупного (2x2) — четыре четверти, часть q рисует клетка q
// Мини-карта (bmmap.c): ScanG части миссии (u16, MCD.ScanG — кадр SCANG.DAT scanG + 35, 0 — нет)
#define TV_SCANG  12672        // 256 x 2 байта: #3180..#337F
#define TV_UPD    13312        // MAX_BUNITS x UPD_SIZE: #3400..#3DFF (#3100..#3147 — раны, bfire.h TV_WOUNDS)
#define UPD_SIZE  64
#define UPD_PART  (TE_SIZE + 2)
#define UPD_MAX   6

typedef struct {
	uint16_t set[TL_SETS];     // ресурсы MCDSET наборов миссии
	uint16_t tset[TL_SETS];    // ресурсы TILESET тех же наборов
	uint8_t ns;
	uint8_t used[32];          // какие части реально попали на карту (mapgen_used)
	uint8_t page;              // рабочая страница: туда пишутся таблицы
} tiles_req_t;

// Загрузить тайлсеты и собрать таблицы частей миссии: вид для блита (TL_TILES),
// смещения (TL_YOFS), цену прохода и двери (pathfind.h). Возвращает число частей;
// выданные страницы пула — в pages/nps (их освобождает вызывающий), дверей — в ndoors.
uint16_t tiles_load(const tiles_req_t *q, uint8_t *pages, uint8_t *nps,
		    uint8_t *npages, uint8_t *ndoors) __banked;

// Конец боя: страницы GEO.PAK, отданные наборам тайлов и листам, — снова его (1 — были взяты:
// пакет перечитать с карты, res.h sd_geo_reload)
uint8_t bpg_release(void) __banked;

// Лист спрайтов (SPRSET) в свою страницу пула, таблица кадров — по адресу dst.
// want == 0 — кадры 0..n-1 подряд, иначе n номеров из want (буфер вызывающего: он
// должен лежать в стеке, страница банка вызывающего при вызове отключена).
uint8_t sheet_load(uint16_t res, uint8_t *page, uint8_t *np, uint8_t n,
		   const uint8_t *want, far_t dst) __banked;
// Ещё n кадров (first..) листа, уже загруженного sheet_load в page, — таблицей по адресу dst
void sheet_more(uint8_t page, uint16_t first, uint8_t n, far_t dst) __banked;

#endif
