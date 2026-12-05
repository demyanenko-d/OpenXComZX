// Предметы боя (банк 33): список bitem_t в рабочей странице боя (loader.h TL_BITEMS).
// Порт той части BattlescapeGenerator::deployXCOM (REF/OpenXcom/src/Battlescape/
// BattlescapeGenerator.cpp:645-796), что раскладывает снаряжение по бойцам: placeItemByLayout —
// раскладка бойца в кампании (inv_t, state.h) уже готова, её просто переносим. autoEquip (бойцу без
// раскладки — оружие из груза корабля) — вместе с грузом на земле; пока в отладочном бою без
// экипажа бойцу даётся первое доступное без исследований оружие с обоймой.
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "far.h"
#include "pages.h"
#include "res.h"
#include "rules.h"
#include "res_ids.h"
#include "str_ids.h"
#include "state.h"
#include "loader.h"
#include "units.h"
#include "bitems.h"
#include "bequip.h"
#include "bfx.h"
#include "bfire.h"
#include "blight.h"
#include "game.h"
#include "bsprite.h"

static uint8_t bi_n;                     // занято записей

static far_t bi_at(uint8_t page, uint8_t i)
{
	return FAR(page + 1, TL_BITEMS) + (uint16_t)i * sizeof(bitem_t);
}

// Секция инвентаря по названию (STR_RIGHT_HAND и т. п.), #FF — нет
static uint8_t sec_named(uint16_t name)
{
	rtab_t t;
	if (!rtab_open(RES_RULE_INVS, &t)) return 0xFF;
	for (uint16_t i = 0; i < t.n; i++) {
		uint16_t w = rtab_word(&t, i, 0);    // сравнение — с копией (SDCC 4.5)
		if (w == name) return (uint8_t)i;
	}
	return 0xFF;
}

uint8_t bi_dbg;                          // сценарии: тип предмета (BT_*) отладочному бою вместо оружия;
                                         // 2 — оружие с обоймой со взрывчаткой, 10 — ракетомёт (waypoints)

// Отладочное оружие: первое ручное огнестрельное без исследований, что продаётся, и его обойма

static uint8_t debug_gun(uint16_t *gun, uint16_t *clip, uint8_t *rounds)
{
	rtab_t t;
	r_items_t it;
	uint8_t d = bi_dbg;
	if (!rtab_open(RES_RULE_ITEMS, &t)) return 0;
	for (uint16_t i = 0; i < t.n; i++) {
		rtab_get(&t, i, &it);
		if (d && d != BT_AMMO && d != 10) {
			// аптечка и пси-оружие пришельцев не продаются (costBuy нет) — их берём без этого условия
			if (it.battle_type != d || it.requires.n || (!it.cost_buy && d != BT_MEDIKIT && d != 9)) continue;
			*gun = i; *clip = 0xFFFF; *rounds = 0;
			return 1;
		}
		if (it.battle_type != BT_FIREARM || !it.compatible_ammo.n
		    || (it.flags & ITEMS_F_FIXED_WEAPON)) continue;   // не оружие танка
		if (d == 10 ? !it.waypoints : it.requires.n || !it.cost_buy) continue;   // ракетомёт — и с исследованием
		uint16_t a;
		uint8_t k = 0;
		do rtab_tail(&t, it.compatible_ammo.off + k * 2, &a, 2);   // 2: обойма DT_HE (Heavy Cannon HE, GC-HE)
		while (d == BT_AMMO && (uint8_t)rtab_word(&t, a, offsetof(r_items_t, damage_type)) != 3 && ++k < it.compatible_ammo.n);
		if (k == it.compatible_ammo.n) continue;
		*gun = i; *clip = a;
		rtab_get(&t, a, &it);
		*rounds = it.clip_size > 0 ? (uint8_t)it.clip_size : 0;
		return 1;
	}
	return 0;
}

static void hands_build(uint8_t page, uint8_t n);

uint8_t bi_crew(uint8_t page, const uint8_t *sol, uint8_t n) __banked
{
	bitem_t b;
	bi_n = 0;
	far_fill(FAR(page + 1, TL_BITEMS), BI_NONE, (uint16_t)BI_MAX * sizeof(bitem_t));
	far_fill(WOUNDS_AT(page, 0), 0, MAX_UNITS * 6);   // смертельных ран нет (bfire.h; следующая фаза их хранит)
	uint8_t old = pg_map3(STATE_PAGE);
	uint16_t ninv = ST->ninv;
	pg_map3(old);
	uint8_t rh = sec_named(STR_RIGHT_HAND);
	uint8_t who[MAX_UNITS], craft = NONE8;
	for (uint8_t u = 0; u < n; u++) {
		uint8_t got = 0, s = sol[u];
		if (s != 0xFF && craft == NONE8)     // корабль отряда — по первому солдату
			far_read(FAR(SOLDIER_PAGE, 0) + (uint16_t)s * sizeof(soldier_t) + offsetof(soldier_t, craft), &craft, 1);
		if (s != 0xFF)
			for (uint16_t k = 0; k < ninv && bi_n < BI_MAX; k++) {
				inv_t v;
				far_read(FAR(INV_PAGE, 0) + k * sizeof v, &v, sizeof v);
				if (v.soldier != s) continue;
				b.owner = u; b.slot = v.slot; b.x = v.x; b.y = v.y;
				b.item = v.item; b.ammo = v.ammo;
				b.rounds = v.rounds > 255 ? 255 : (uint8_t)v.rounds;
				b.z = 0;
				far_write(bi_at(page, bi_n++), &b, sizeof b);
				got = 1;
			}
		if (u < MAX_UNITS) who[u] = s != 0xFF && !got ? s : 0xFF;   // без раскладки — autoEquip
		if (!got && s == 0xFF && rh != 0xFF && bi_n < BI_MAX) {   // отладочный бой
			uint16_t gun, clip;
			uint8_t r;
			if (debug_gun(&gun, &clip, &r)) {
				b.owner = u; b.slot = rh; b.x = b.y = 0; b.z = 0;
				b.item = gun; b.ammo = clip; b.rounds = r;
				far_write(bi_at(page, bi_n++), &b, sizeof b);
			}
		}
	}
	if (craft != NONE8 && n) {               // груз корабля: бойцам без раскладки и на землю (bequip.c)
		beq_t q;
		far_read(FAR(page + 1, TL_UNITS), &q.gx, 3);   // земля — клетка первого бойца (x, y, z)
		q.page = page; q.nb = bi_n; q.craft = craft; q.n = n < MAX_UNITS ? n : MAX_UNITS; q.who = who;
		bi_n = be_auto(&q);
	}
	bi_n = be_aliens(page, bi_n, n);         // предметы пришельцев (bequip.c)
	hands_build(page, n + far_byte(FAR(page + 1, TL_ANUM)));   // руки бойцов, пришельцев и мирных
	fx_build(page, n + far_byte(FAR(page + 1, TL_ANUM)));   // кадры пуль и вспышек (bfx.c)
	return bi_n;
}

// После боя (bdeb.c campaign): вещи выживших бойцов (n — их число) — обратно в их записи inv_t
// кампании, как они лежат в бою (раскладка — InventoryState::saveEquipmentLayout; брошенное,
// потраченное и подобранное — как есть: иначе брошенная граната и пустые обоймы «возвращались»).
// Взведённая граната сохраняется невзведённой. Погибших снимает soldier_delete
void bi_save(uint8_t page, uint8_t n) __banked
{
	rtab_t t;
	if (!rtab_open(RES_RULE_ITEMS, &t)) return;
	for (uint8_t u = 0; u < n; u++) {
		unit_t x;
		far_read(UNITS_FAR + (uint16_t)u * sizeof x, &x, sizeof x);
		if (x.sol == 0xFF || (!x.alive && !x.hp)) continue;
		uint8_t had = 0;                         // без своей раскладки — снаряжён из груза корабля
		for (uint16_t i = 0; i < ST->ninv && !had; i++) {   //   (autoEquip): груз остаётся за кораблём
			inv_t v;
			inv_get(i, &v);
			uint8_t vs = v.soldier, xs = x.sol;  // сравнения — с копиями (SDCC 4.5)
			had = vs == xs;
		}
		if (!had) continue;
		inv_clear_soldier(x.sol);
		for (uint16_t i = 0; i < BI_MAX; i++) {
			bitem_t b;
			far_read(bi_at(page, (uint8_t)i), &b, sizeof b);
			if (b.owner != u || b.item >= t.n) continue;
			uint16_t k = inv_alloc();
			if (k == INV_NONE) break;
			uint8_t bt = (uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, battle_type));
			inv_t v;
			v.soldier = x.sol; v.slot = b.slot; v.x = b.x; v.y = b.y;
			v.item = b.item; v.ammo = b.ammo;
			v.rounds = bt == BT_GRENADE || bt == BT_PROXIMITYGRENADE ? 0 : b.rounds;
			if (bt == BT_MEDIKIT) { v.ammo = 0xFFFF; v.rounds = 0; }   // аптечка с базы — снова полная (bmedi.c)
			inv_put(k, &v);
		}
	}
}

// Следующая фаза миссии (BattlescapeGenerator::nextStage :297-411, carryToNextStage): остаются
// только вещи бойцов (n — их число; у погибших и оглушённых они уже на земле), лежавшее на земле
// — в итог фазы (bdeb.c) и прочь; записи — подряд с начала. Предметы новых пришельцев, кадры рук
uint8_t bi_stage(uint8_t page, uint8_t n) __banked
{
	bitem_t b;
	uint8_t k = 0;
	for (uint16_t i = 0; i < BI_MAX; i++) {
		far_read(bi_at(page, (uint8_t)i), &b, sizeof b);
		if (b.owner >= n || !far_byte(UNITS_FAR + (uint16_t)b.owner * sizeof(unit_t) + offsetof(unit_t, alive))) continue;
		if (k != i) far_write(bi_at(page, k), &b, sizeof b);
		k++;
	}
	far_fill(bi_at(page, k), BI_NONE, (uint16_t)(BI_MAX - k) * sizeof(bitem_t));
	bi_n = be_aliens(page, k, n);
	hands_build(page, n + far_byte(FAR(page + 1, TL_ANUM)));
	fx_build(page, n + far_byte(FAR(page + 1, TL_ANUM)));
	return bi_n;
}

// Оружие в руках для вида (UnitSprite::setBattleUnit :92-101: itemR / itemL, встроенное isFixed —
// нет; кадр HANDOB.PCK handSprite + направление): у юнита — слоты кадров предметов в руках
// (loader.h TL_UHS), кадры слота — 8 направлений; пиксели нужных кадров копируются подряд в свою
// страницу (TL_HANDPG): весь HANDOB TFTD (440 кадров) держать в бою не на что. HANDOB читается в
// слот кэша SD. n — юнитов всего (бойцы, пришельцы, мирные). Слоты сменились — спрайты юнитов
// собираются заново (bsprite.c)
static void hands_build(uint8_t page, uint8_t n)
{
	far_t t = FAR(page + 1, 0);
	uint8_t hp;
	sh_reset();                          // пиксели кадров в руках переписываются — затенённые копии устарели
	far_read(t + TL_HANDPG, &hp, 1);
	far_fill(t + TL_UHS, 0, MAX_BUNITS * 2);
	far_fill(t + TL_HAND, 0, HAND_MAX * 8 * TE_SIZE);
	us_reset(page);
	res_t r;
	if (hp == PG_NONE || !res_find(RES_HANDOB_PCK, &r)) return;
	uint16_t nfr = far_word(r.phys), pos = 0;
	far_t fdata = r.phys + 4 + (uint32_t)nfr * 6;
	int16_t spr[HAND_MAX];
	uint8_t ns = 0;
	if (n > MAX_BUNITS) n = MAX_BUNITS;
	// Один проход по предметам: юнитов с пришельцами до 40, поиск руки каждого (bi_hand) — секунды
	uint8_t rh = sec_named(STR_RIGHT_HAND), lh = sec_named(STR_LEFT_HAND);
	rtab_t it_t;
	if (!rtab_open(RES_RULE_ITEMS, &it_t)) return;
	for (uint8_t i = 0; i < bi_n; i++) {
		bitem_t b;
		r_items_t it;
		far_read(bi_at(page, i), &b, sizeof b);
		uint8_t o = b.owner, sl = b.slot;        // сравнения — с копиями (SDCC 4.5)
		if (o >= n || (sl != rh && sl != lh) || b.item >= it_t.n) continue;
		uint8_t side = sl == rh ? 0 : 1;         // 0 — правая рука, 1 — левая
		{
			rtab_get(&it_t, b.item, &it);
			int16_t hsp = it.hand_sprite;
			if (hsp < 0 || (it.flags & ITEMS_F_FIXED_WEAPON)) continue;
			uint8_t s = 0;
			while (s < ns && spr[s] != hsp) s++;
			if (s == ns) {
				if (ns == HAND_MAX) continue;
				for (uint8_t d = 0; d < 8; d++) {
					uint16_t fr = (uint16_t)hsp + d;
					uint8_t e6[6], te[TE_SIZE];
					memset(te, 0, TE_SIZE);
					if (fr < nfr) {
						far_read(r.phys + 4 + (uint32_t)fr * 6, e6, 6);
						uint16_t sz = (uint16_t)e6[2] * e6[3];
						if (sz && pos + sz <= 16384) {   // ширина кадра SPRSET чётная (DMA словами)
							far_copy(FAR(hp, pos), fdata + ((uint32_t)(e6[4] | (e6[5] << 8)) << 1), sz);
							te[0] = hp; te[1] = (uint8_t)pos; te[2] = (uint8_t)(pos >> 8);
							te[3] = (uint8_t)(e6[2] / 2 - 1); te[4] = e6[3];
							te[5] = e6[0]; te[6] = e6[1]; te[7] = e6[2];
							pos += (sz + 1) & ~1u;
						}
					}
					far_write(t + TL_HAND + (uint16_t)(ns * 8 + d) * TE_SIZE, te, TE_SIZE);
				}
				spr[ns++] = hsp;
			}
			uint8_t v = (uint8_t)(s + 1) | ((it.flags & ITEMS_F_TWO_HANDED) ? 0x80 : 0);
			far_write(t + TL_UHS + o * 2 + side, &v, 1);
		}
	}
}

// Записей занято не меньше n (инвентарь боя завёл запись за прежним концом)
void bi_used(uint8_t n) __banked
{
	uint8_t c = bi_n;                        // сравнение — с копией (SDCC 4.5)
	if (n > c) bi_n = n;
}

// Предметы в руках сменились (инвентарь боя) — слоты и кадры оружия на спрайтах заново
void bi_hands(uint8_t page, uint8_t n) __banked
{
	hands_build(page, n);
}

uint8_t bi_spend(uint8_t page, uint8_t unit, uint8_t right) __banked
{
	uint8_t h = sec_named(right ? STR_RIGHT_HAND : STR_LEFT_HAND);
	bitem_t b;
	for (uint8_t i = 0; i < bi_n; i++) {
		far_read(bi_at(page, i), &b, sizeof b);
		if (b.owner != unit || b.slot != h) continue;
		if (b.rounds) { b.rounds--; far_write(bi_at(page, i), &b, sizeof b); }
		return b.rounds;
	}
	return 0;
}

uint16_t bi_grenade(uint8_t page, uint8_t unit, uint8_t *hand) __banked
{
	rtab_t t;
	bitem_t b;
	uint8_t rh = sec_named(STR_RIGHT_HAND), lh = sec_named(STR_LEFT_HAND), gi = 0xFF, fr = 0, fl = 0;
	if (rh == 0xFF || lh == 0xFF || !rtab_open(RES_RULE_ITEMS, &t)) return 0xFFFF;
	for (uint8_t i = 0; i < bi_n; i++) {
		far_read(bi_at(page, i), &b, sizeof b);
		if (b.owner != unit) continue;
		uint8_t s = b.slot;                  // сравнения — с копией (SDCC 4.5)
		if (s == rh) fr = 1;
		else if (s == lh) fl = 1;
		else if (gi == 0xFF && b.item < t.n
			 && (uint8_t)rtab_word(&t, b.item, offsetof(r_items_t, battle_type)) == BT_GRENADE) gi = i;
	}
	if (gi == 0xFF || (fl && fr)) return 0xFFFF;
	far_read(bi_at(page, gi), &b, sizeof b);
	if (hand) {                              // взять в руку
		*hand = fl ? 1 : 0;
		b.slot = fl ? rh : lh;
		b.x = b.y = 0;
		far_write(bi_at(page, gi), &b, sizeof b);
	}
	return b.item;
}

uint16_t bi_hand(uint8_t page, uint8_t unit, uint8_t right, bitem_t *out) __banked
{
	uint8_t h = sec_named(right ? STR_RIGHT_HAND : STR_LEFT_HAND), un = unit, n = bi_n;
	if (h == 0xFF) return 0;
	// записи — прямо из страницы предметов в Win3 (дальнее чтение на запись — ~2 % хода ИИ: оружие
	// в руках спрашивают огонь в ответ и выбор цели на каждом шаге); как прежде, без находки в out
	// остаётся последняя просмотренная запись
	uint8_t old = pg_map3((uint8_t)(page + 1));
	const bitem_t *b = (const bitem_t *)(0xC000 + TL_BITEMS);
	uint16_t r = 0;
	for (uint8_t i = 0; i < n; i++, b++)
		if (b->owner == un && b->slot == h) { r = (uint16_t)i + 1; break; }
	if (r) *out = *b;
	else if (n) *out = b[-1];
	pg_map3(old);
	return r;
}
