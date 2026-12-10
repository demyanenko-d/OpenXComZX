// Кадры эффектов и предметы на полу (банк 32): частицы пуль и вспышки попадания для оружия миссии
// (fx_build), кадры FLOOROB предметов на полу, трупы. Полёт пули и брошенного, площадной взрыв и камера
// за снарядом — bfly.c (банк 42).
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
#include "sfx.h"
#include "bfxv.h"
#include "bsmoke.h"
#include "loader.h"
#include "units.h"
#include "bitems.h"
#include "bview.h"
#include "bfx.h"
extern uint8_t bp_wpn;                   // bproj.c

// Что летит и как вспыхивает: тип пули — обоймы, иначе оружия; скорость — обеих
// (у оружия без обоймы — только его); вспышка — того, чем стреляют (обойма или оружие)
void fx_params(const rtab_t *t, uint16_t weapon, uint16_t ammo, fxp_t *p) __banked
{
	r_items_t w, a;
	rtab_get(t, weapon, &w);
	int16_t sp = 6;
	p->bs = -1;
	if (ammo != 0xFFFF && ammo < t->n) {
		rtab_get(t, ammo, &a);
		p->bs = a.bullet_sprite;
		sp += a.bullet_speed;
	} else memcpy(&a, &w, sizeof a);
	if (p->bs == -1) p->bs = w.bullet_sprite;
	sp += w.bullet_speed;
	p->speed = sp < 1 ? 1 : sp > 255 ? 255 : (uint8_t)sp;
	p->anim = a.hit_animation;
	// звук выстрела — обоймы, иначе оружия (ProjectileFlyBState.cpp:353-359); попадания — того, чем
	// стреляют (ExplosionBState.cpp:149)
	p->fsnd = a.fire_sound != -1 ? a.fire_sound : w.fire_sound;
	p->hsnd = a.hit_sound;
	p->es = a.explosion_speed;
	// Снаряд со взрывчаткой (ExplosionBState::init :78-80, getExplosionRadius — RuleItem.cpp:541-571):
	// вспышки пули нет — взрывается площадным взрывом (bexpl.c ex_shot)
	int16_t rad = a.blast_radius;
	uint8_t dt = a.damage_type;
	if (rad < 0) rad = dt == 2 ? 1 : (dt == 3 || dt == 6 || dt == 9) ? a.power / 20 : 0;
	p->aoe = rad && a.battle_type != BT_MELEE;
	if (p->aoe) p->anim = -1;
}

// Кадр fr набора (SPRSET в слоте кэша) — пиксели подряд в страницу pg с *pos, запись для блита
static void copy_frame(const res_t *r, uint16_t fr, uint8_t pg, uint16_t *pos, uint8_t *te)
{
	uint16_t nfr = far_word(r->phys);
	uint8_t e6[6];
	memset(te, 0, TE_SIZE);
	if (fr >= nfr) return;
	far_read(r->phys + 4 + (uint32_t)fr * 6, e6, 6);
	uint16_t sz = (uint16_t)e6[2] * e6[3];
	if (!sz || *pos + sz > 16384) return;
	far_t fdata = r->phys + 4 + (uint32_t)nfr * 6;
	far_copy(FAR(pg, *pos), fdata + ((uint32_t)(e6[4] | (e6[5] << 8)) << 1), sz);
	te[0] = pg; te[1] = (uint8_t)*pos; te[2] = (uint8_t)(*pos >> 8);
	te[3] = (uint8_t)(e6[2] / 2 - 1); te[4] = e6[3];
	te[5] = e6[0]; te[6] = e6[1]; te[7] = e6[2];
	*pos += (sz + 1) & ~1u;
}

// Слот кадра FLOOROB fs (кадр — в страницу TV_FXPG вслед за прочими); #FF — нет места
static uint8_t fl_slot(far_t t3, int16_t fs)
{
	uint8_t n = far_byte(t3 + TV_FLN), k;
	for (k = 0; k < n; k++) {
		int16_t v;
		far_read(t3 + TV_FLKEY + k * 2, &v, 2);
		if (v == fs) return k;
	}
	res_t r;
	uint8_t pg = far_byte(t3 + TV_FXPG), te[TE_SIZE];
	uint16_t pos;
	if (n >= FL_MAX || pg == PG_NONE || !res_find(RES_FLOOROB_PCK, &r)) return 0xFF;
	far_read(t3 + TV_FXPOS, &pos, 2);
	copy_frame(&r, (uint16_t)fs, pg, &pos, te);
	far_write(t3 + TV_FXPOS, &pos, 2);
	far_write(t3 + TV_FLTE + n * TE_SIZE, te, TE_SIZE);
	far_write(t3 + TV_FLKEY + n * 2, &fs, 2);
	n++;
	far_write(t3 + TV_FLN, &n, 1);
	return k;
}

// Предмет item на пол клетки: на виду — самый тяжёлый (Tile::getTopItemSprite)
static void fl_put(far_t t3, uint8_t x, uint8_t y, uint8_t z, uint16_t item)
{
	rtab_t t;
	r_items_t it;
	uint8_t n = far_byte(t3 + TV_FLOOR), e[6], i;
	if (!rtab_open(RES_RULE_ITEMS, &t) || item >= t.n) return;
	rtab_get(&t, item, &it);
	if (it.floor_sprite < 0) return;
	for (i = 0; i < n; i++) {
		far_read(t3 + TV_FLOOR + 1 + i * 6, e, 6);
		if (e[0] == x && e[1] == y && e[2] == z) break;
	}
	if (i < n && it.weight <= (uint8_t)rtab_word(&t, (uint16_t)(e[4] | (e[5] << 8)), offsetof(r_items_t, weight))) return;
	if (i == n && n >= FI_MAX) return;
	uint8_t s = fl_slot(t3, it.floor_sprite);
	if (s == 0xFF) return;
	e[0] = x; e[1] = y; e[2] = z; e[3] = s; e[4] = (uint8_t)item; e[5] = (uint8_t)(item >> 8);
	far_write(t3 + TV_FLOOR + 1 + i * 6, e, 6);
	if (i == n) { n++; far_write(t3 + TV_FLOOR, &n, 1); }
}

// Предмет b на пол клетки (x, y, z) — запись bitem_t i (BI_DROP: упало в бою, не груз корабля)
static void drop(uint8_t page, far_t t3, uint16_t i, bitem_t *b, uint8_t x, uint8_t y, uint8_t z)
{
	b->owner = BI_GROUND; b->slot = BI_DROP; b->x = x; b->y = y; b->z = z;
	far_write(FAR(page + 1, TL_BITEMS) + i * sizeof *b, b, sizeof *b);
	fl_put(t3, x, y, z, b->item);
}

// convertUnitToCorpse (UnitDieBState): всё, что было у юнита, — на пол его клетки, туда же труп
// (armors corpseBattle; у крупного — по четверти на клетку) записями bitem_t
void fl_corpse(uint8_t page, uint8_t unit, uint8_t x, uint8_t y, uint8_t z, uint8_t size, uint16_t armor) __banked
{
	far_t t3 = FAR(page + 2, 0), tb = FAR(page + 1, TL_BITEMS);
	rtab_t t;
	r_armors_t a;
	bitem_t b;
	for (uint16_t i = 0; i < BI_MAX; i++) {
		far_read(tb + i * sizeof b, &b, sizeof b);
		if (b.owner == unit) drop(page, t3, i, &b, x, y, z);
	}
	if (!rtab_open(RES_RULE_ARMORS, &t) || armor >= t.n) return;
	rtab_get(&t, armor, &a);
	uint8_t k = size > 1 ? 4 : 1;
	uint16_t i = 0;
	for (uint8_t q = 0; q < k && q < a.corpse_battle.n; q++) {   // крупный: по клетке на четверть
		uint16_t c;
		rtab_tail(&t, a.corpse_battle.off + q * 2, &c, 2);
		for (; i < BI_MAX; i++) {                      // свободная запись
			far_read(tb + i * sizeof b, &b, 1);
			if (b.owner == BI_NONE) break;
		}
		if (i == BI_MAX) return;
		b.item = c; b.ammo = 0xFFFF; b.rounds = 0;
		drop(page, t3, i, &b, (uint8_t)(x + (q & 1)), (uint8_t)(y + (q >> 1)), z);
		bi_used((uint8_t)(i + 1));
	}
}

uint8_t fx_melee(uint8_t page, int16_t vx, int16_t vy, int16_t vz, uint16_t item) __banked
{
	rtab_t t;
	if (!rtab_open(RES_RULE_ITEMS, &t) || item >= t.n) return 0;
	int16_t key = FXH_MELEE | (int16_t)rtab_word(&t, item, offsetof(r_items_t, melee_animation));
	uint8_t es = (uint8_t)rtab_word(&t, item, offsetof(r_items_t, explosion_speed));
	fv_begin();                                  // чистое окно камеры — фон кадров (bfxv.c)
	return fx_hit(page, vx, vy, vz, key, es, MELEE_N, 25);
}

void fx_build(uint8_t page, uint8_t n) __banked
{
	far_t t3 = FAR(page + 2, 0);
	uint8_t pg, nb = 0, nh = 0;
	bp_wpn = 0;                                  // путевых точек ракеты нет (bproj.c)
	fx_cam(FC_DROP);                             // камеру выстрела не возвращать (память банка 42 не обнулена)
	far_fill(t3 + TV_FLOOR, 0, 1);               // на полу пусто, кадров нет
	far_fill(t3 + TV_FLN, 0, 1);
	uint16_t pos = 0;
	int16_t key;
	rtab_t t;
	far_read(t3 + TV_FXPG, &pg, 1);
	key = -1;                                    // слоты пусты
	for (uint8_t k = 0; k < FXB_MAX; k++) far_write(t3 + TV_FXB + k * FXB_SIZE, &key, 2);
	for (uint8_t k = 0; k < FXH_MAX; k++) far_write(t3 + TV_FXH + k * FXH_SIZE, &key, 2);
	if (pg == PG_NONE || !rtab_open(RES_RULE_ITEMS, &t)) return;
	if (n > MAX_BUNITS) n = MAX_BUNITS;
	int16_t bkeys[FXB_MAX], hkeys[FXH_MAX];
	for (uint8_t u = 0; u < n; u++)              // что стреляет у отряда: типы пуль и вспышек
		for (uint8_t side = 0; side < 2; side++) {
			bitem_t b;
			fxp_t p;
			if (!bi_hand(page, u, side == 0, &b) || b.item >= t.n) continue;
			fx_params(&t, b.item, b.ammo, &p);
			uint8_t k;
			if (p.bs >= 0) {
				for (k = 0; k < nb && bkeys[k] != p.bs; k++) ;
				if (k == nb && nb < FXB_MAX) bkeys[nb++] = p.bs;
			}
			if (p.anim >= 0) {
				for (k = 0; k < nh && hkeys[k] != p.anim; k++) ;
				if (k == nh && nh < FXH_MAX) hkeys[nh++] = p.anim;
			}
			if ((uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, tu_melee))) {   // удар: кадры HIT.PCK
				int16_t mk = FXH_MELEE | (int16_t)rtab_word(&t, b.item, offsetof(r_items_t, melee_animation));
				for (k = 0; k < nh && hkeys[k] != mk; k++) ;
				if (k == nh && nh < FXH_MAX) hkeys[nh++] = mk;
			}
		}
	res_t r;
	uint8_t te[TE_SIZE];
	// под водой — свой набор частиц (Map.cpp:160-167: UnderwaterProjectiles), если он есть (TFTD)
	if (nb && ((bat_depth() && res_find(RES_BULLETS2, &r)) || res_find(RES_BULLETS, &r))) {      // частицы, за ними тени (BULLETS: 385 + 385)
		uint16_t half = far_word(r.phys) / 2;
		for (uint8_t k = 0; k < nb; k++) {
			far_t o = t3 + TV_FXB + k * FXB_SIZE;
			far_write(o, &bkeys[k], 2);
			for (uint8_t i = 0; i < 2 * PART_N; i++) {
				uint16_t fr = (uint16_t)bkeys[k] * PART_N + (i % PART_N) + (i >= PART_N ? half : 0);
				copy_frame(&r, fr, pg, &pos, te);
				far_write(o + 2 + i * TE_SIZE, te, TE_SIZE);
			}
		}
	}
	if (res_find(RES_SMOKE_PCK, &r)) {           // огонь и дым (Map.cpp:883-907; smokeOffset UFO 8, TFTD 56, под водой 8)
		uint8_t so = res_game() == 2 && !bat_depth() ? 56 : 8;
		for (uint8_t i = 0; i < SM_FR; i++) {
			copy_frame(&r, i == 4 ? 4 : i ? (uint16_t)(so + i - 1) : 0, pg, &pos, te);   // 4 — огонь на юните
			far_write(FAR(page + 1, TL_SMTE) + i * TE_SIZE, te, TE_SIZE);
		}
	}
	far_fill(FAR(page + 1, TL_SMN), 0, 1);
	for (uint8_t k = 0; k < nh; k++) {           // вспышки пуль — SMOKE.PCK по 10 кадров, удары — HIT.PCK по 4
		uint8_t ml = (hkeys[k] & FXH_MELEE) != 0;
		if (!res_find(ml ? RES_HIT_PCK : RES_SMOKE_PCK, &r)) continue;
		far_t o = t3 + TV_FXH + k * FXH_SIZE;
		far_write(o, &hkeys[k], 2);
		for (uint8_t i = 0; i < HIT_N; i++) {
			if (ml && i >= MELEE_N) memset(te, 0, TE_SIZE);
			else copy_frame(&r, (uint16_t)(hkeys[k] & ~FXH_MELEE) + i, pg, &pos, te);
			far_write(o + 2 + i * TE_SIZE, te, TE_SIZE);
		}
	}
	far_write(t3 + TV_FXPOS, &pos, 2);
	for (uint16_t i = 0; i < BI_MAX; i++) {      // лежащее на земле (груз корабля) — на пол
		bitem_t b;
		far_read(FAR(page + 1, TL_BITEMS) + i * sizeof b, &b, sizeof b);
		if (b.owner == BI_GROUND) fl_put(t3, b.x, b.y, b.z, b.item);
	}
}

uint8_t fl_frame(uint8_t page, int16_t fs, uint8_t *te) __banked
{
	far_t t3 = FAR(page + 2, 0);
	uint8_t k = fs >= 0 ? fl_slot(t3, fs) : 0xFF;
	if (k == 0xFF) return 0;
	far_read(t3 + TV_FLTE + k * TE_SIZE, te, TE_SIZE);
	return 1;
}

// Тень брошенного (Map::drawTerrain: blitNShade(…, 16) — точка становится последним цветом своего блока из
// 16): копия кадра te в страницу кадров FLOOROB за последним (TV_FXPOS не сдвигается — место временное, до
// следующего кадра на пол); места нет — sh[7] = 0 (без тени)
void fl_shade(uint8_t page, const uint8_t *te, uint8_t *sh) __banked
{
	uint16_t pos, sz = (uint16_t)te[7] * te[4];
	far_read(FAR(page + 2, TV_FXPOS), &pos, 2);
	memcpy(sh, te, TE_SIZE);
	if (pos + sz > 16384) { sh[7] = 0; return; }
	far_t src = FAR(te[0], te[1] | (te[2] << 8)), dst = FAR(te[0], pos);
	for (uint16_t o = 0; o < sz; o += 64) {
		uint8_t b[64], n = (uint8_t)(sz - o < 64 ? sz - o : 64);
		far_read(src + o, b, n);
		for (uint8_t k = 0; k < n; k++) if (b[k]) b[k] |= 15;
		far_write(dst + o, b, n);
	}
	sh[1] = (uint8_t)pos; sh[2] = (uint8_t)(pos >> 8);
}

void fl_drop(uint8_t page, uint16_t i, uint8_t x, uint8_t y, uint8_t z) __banked
{
	bitem_t b;
	far_read(FAR(page + 1, TL_BITEMS) + i * sizeof b, &b, sizeof b);
	drop(page, FAR(page + 2, 0), i, &b, x, y, z);
}

void fl_rebuild(uint8_t page) __banked
{
	far_t t3 = FAR(page + 2, 0);
	far_fill(t3 + TV_FLOOR, 0, 1);
	for (uint16_t i = 0; i < BI_MAX; i++) {
		bitem_t b;
		far_read(FAR(page + 1, TL_BITEMS) + i * sizeof b, &b, sizeof b);
		if (b.owner == BI_GROUND) fl_put(t3, b.x, b.y, b.z, b.item);
	}
	// огонь и дым (bsmoke.c) — виду: кадр по Map.cpp:883-907 — огонь 0, дым smokeOffset +
	// floor(smoke / 6 - 0.1) (без анимации и её сдвига: кадры у нас не бегут)
	uint8_t e[FS_SIZE], k = 0, m = fs_count();
	for (uint8_t i = 0; i < m && k < SM_MAX; i++) {
		fs_at(i, e);
		if (!e[4]) continue;
		uint8_t f = 0;
		if (!e[3]) { uint8_t s = (uint8_t)((e[4] - 1) / 6); f = (uint8_t)(1 + (s > 2 ? 2 : s)); }
		uint8_t r[3] = { e[0], e[1], (uint8_t)(e[2] << 4 | f) };
		// по порядку отрисовки — этаж, ряд y, x (вид идёт по списку вместе с клетками): вставкой
		uint16_t key = ((uint16_t)e[2] << 12) | ((uint16_t)e[1] << 6) | e[0];
		uint8_t j = k;
		while (j) {
			uint8_t q[3];
			far_read(FAR(page + 1, TL_SM) + (uint16_t)(j - 1) * 3, q, 3);
			if ((((uint16_t)(q[2] >> 4) << 12) | ((uint16_t)q[1] << 6) | q[0]) <= key) break;
			far_write(FAR(page + 1, TL_SM) + (uint16_t)j * 3, q, 3);
			j--;
		}
		far_write(FAR(page + 1, TL_SM) + (uint16_t)j * 3, r, 3);
		k++;
	}
	far_write(FAR(page + 1, TL_SMN), &k, 1);
}
