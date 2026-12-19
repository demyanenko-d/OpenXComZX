// Разбор боя (банк 37): первая страница DebriefingState (REF/OpenXcom/src/Battlescape/
// DebriefingState.cpp): окно на фоне BACK01.SCR, заголовок по исходу (:1328-1425), шапка
// «предмет / количество / очки», список ненулевых строк очков с точками (setColumns(3, 224, 30, 64),
// количество и очки — вторым цветом), итог (_lstTotal, сразу под списком: :400-410), оценка по
// итогу (:412-433) и OK. Очки — prepareDebriefing (:1153-1210, 1650-1771): убитый отрядом пришелец
// — его value, оглушённый и подобранный — value · 2, труп и предметы пришельцев — их recoveryPoints
// (только если поле осталось за отрядом), погибший боец — минус value, отряд не вернулся — корабль
// потерян; мирный житель: убит пришельцами (или бой проигран) — минус value, отрядом — минус
// value + 2·(value/3), спасён — value; прервали — боец вне корабля пропал без вести (минус value).
// Цели миссии (:806, 822-833, 1104-1137, 1340-1432): прервали, но цели снесены (allObjectivesDestroyed) —
// успех; строки objectiveComplete / objectiveFailed развёртывания с очками. Мирные прошлых фаз —
// по итогу всей миссии (nextStage ставит их в goToTimeOut, разбор считает живых спасёнными или
// убитыми). Итог кампании — campaign() ниже. Чего нет: второй страницы (рост характеристик бойцов).
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include "far.h"
#include "res.h"
#include "res_ids.h"
#include "rules.h"
#include "str_ids.h"
#include "ui_ids.h"
#include "text.h"
#include "state.h"
#include "screens.h"
#include "scrdef.h"
#include "loader.h"
#include "units.h"
#include "bitems.h"
#include "game.h"
#include "bdeb.h"
#include "bact.h"
#include "bstage.h"
#include "bhwp.h"
#include "bexpl.h"

#define DS_MAX 13                        // постоянные строки; за ними — части НЛО (specialType)
#define DS_ALL 24
typedef struct { uint16_t str; uint8_t qty; int16_t score; } dstat_t;
// Память банка (tools/build.ps1 ram = #B800; до #B800 — код)
// сохранение боя (bsave.c reg[]) копирует эту память по адресу — двигать только вместе с ним (#B800..#B88B, опыт #B900)
static dstat_t __at(0xB800) ds[DS_ALL];  // строки в порядке _stats оригинала (до #B878)
static uint8_t __at(0xB880) ds_n;
static uint16_t __at(0xB881) d_title;
static int16_t __at(0xB883) d_total;
static uint8_t __at(0xB885) d_page;      // 1 — окно повышений (PromotionsState) вместо разбора
static uint8_t __at(0xB886) d_prom;      // повышенных в этой миссии
// #B887 — DEB_ACC (bdeb.h)
static uint8_t __at(0xB888) cv_n;        // живые мирные прошлых фаз (goToTimeOut): сколько и их value
static int16_t __at(0xB889) cv_v;
// Ролик конца миссии по исходу (BattlescapeState::finishBattle :2058-2090): прервали — abortCutscene, отряд погиб —
// loseCutscene, иначе winCutscene; winGame / loseGame кончают игру, разбор не показывается
static uint8_t __at(0xB88B) d_cut;       // 0 — нет, 1 — победа, 2 — поражение
// Недостача при перевооружении корабля (breeq.c: список — в памяти банка 23, 46:3F00) — окно CannotReequipState (d_page 2)
static uint8_t __at(0xB88C) d_rq;        // записей
static uint8_t __at(0xB88D) d_rqc;       // корабль
static const uint16_t rank_str[6] = { STR_ROOKIE, STR_SQUADDIE, STR_SERGEANT, STR_CAPTAIN, STR_COLONEL, STR_COMMANDER };

static const uint16_t ds_str[DS_MAX] = {
	STR_ALIENS_KILLED, STR_ALIEN_CORPSES_RECOVERED, STR_LIVE_ALIENS_RECOVERED,
	STR_ALIEN_ARTIFACTS_RECOVERED, 0, 0, STR_CIVILIANS_KILLED_BY_ALIENS, STR_CIVILIANS_KILLED_BY_XCOM_OPERATIVES,
	STR_CIVILIANS_SAVED, STR_XCOM_OPERATIVES_KILLED, STR_XCOM_OPERATIVES_MISSING_IN_ACTION,
	STR_TANKS_DESTROYED, STR_XCOM_CRAFT_LOST,
};
#define D_KILLED 0
#define D_CORPSE 1
#define D_LIVE   2
#define D_ART    3
#define D_OBJ_OK 4                       // objectiveComplete, objectiveFailed — строки развёртывания
#define D_OBJ_NO 5
#define D_CIV_A  6
#define D_CIV_X  7
#define D_CIV_OK 8
#define D_XKIA   9
#define D_MIA    10
#define D_TANK   11                      // техника погибла (bhwp.c)
#define D_CRAFT  12

// Запись i — упавший в бою предмет (BI_DROP) и не труп: 1 — да, сама запись — в *b
static uint8_t dropped(const debreq_t *q, uint16_t i, bitem_t *b, const rtab_t *ti)
{
	far_read(FAR(q->page + 1, TL_BITEMS) + i * sizeof *b, b, sizeof *b);
	if (b->owner != BI_GROUND || b->slot != BI_DROP || b->item >= ti->n) return 0;
	return (uint8_t)rtab_word(ti, b->item, offsetof(r_items_t, battle_type)) != 11;   // BT_CORPSE
}

static void add_stat(uint8_t k, int16_t score)
{
	ds[k].qty++;
	ds[k].score += score;
}

// Итог для кампании (prepareDebriefing, DebriefingState.cpp:853-1070): корабль — домой, место миссии
// исчезает (и при прерывании), НЛО — тоже, а севшее, если отряд не удержал зону, через 5 с
// взлетает; погибшие солдаты — с базы; очки миссии — региону и стране, где стоял корабль; поле
// за отрядом — трупы и предметы пришельцев (с recover) на склад базы корабля (recoverItems:
// оружие и вставленная обойма отдельно). Груз корабля и техника после боя — bloot.c st_reequip.
static void store(uint8_t b, const rtab_t *ti, uint16_t item)
{
	if (b >= MAX_BASES || item >= ti->n || item >= MAX_ITEMS) return;
	if (!(rtab_word(ti, item, offsetof(r_items_t, flags)) & ITEMS_F_RECOVER)) return;
	ST->base[b].items[item]++;
}

// BattleUnit::improveStat (:2268-2275)
static uint8_t improve(uint8_t e)
{
	return e > 10 ? (uint8_t)rng_range(2, 6) : e > 5 ? (uint8_t)rng_range(1, 4) : e > 2 ? (uint8_t)rng_range(1, 3)
		: e ? (uint8_t)rng_range(0, 1) : 0;
}

static void grow(uint8_t *v, uint8_t cap, uint8_t div)
{
	if (cap > *v) *v += (uint8_t)rng_range(0, (uint8_t)((cap - *v) / div + 2));
}

// Выживший боец i (BattleUnit::postMissionProcedures :2195-2261): миссии и убийства, дни лечения
// по потере здоровья (0.5..1.5), рост по опыту (BA_XP, bact.h) до потолков типа солдата: храбрость
// +10 с шансом, реакция/меткость/рукопашная/бросок — improveStat; был опыт (кроме броска) —
// новобранец в рядовые и прибавки к времени, здоровью, силе (до (потолок − значение)/10 + 2) и
// выносливости (/15 + 2). Глобальных повышений званий и второй страницы разбора пока нет
static void post_soldier(const unit_t *u, uint8_t i)
{
	soldier_t s;
	rtab_t t;
	r_soldiers_t sr;
	far_t a = FAR(SOLDIER_PAGE, 0) + (uint16_t)u->sol * sizeof s;
	far_read(a, &s, sizeof s);
	if (!rtab_open(RES_RULE_SOLDIERS, &t) || s.type >= t.n) return;
	rtab_get(&t, s.type, &sr);
	const uint8_t *x = BA_XP + (uint16_t)i * EXP_N;
	rstats_t *c = &s.cur;
	const rstats_t *cap = &sr.stat_caps;
	s.missions++;
	s.kills += x[EXP_KILLS];
	uint8_t hl = u->hp_max > u->hp ? (uint8_t)(u->hp_max - u->hp) : 0;
	s.recovery = (uint8_t)rng_range(hl / 2, hl + hl / 2);
	if (s.recovery) s.craft = NONE8;             // setWoundRecovery: раненый — из корабля
	if (x[EXP_BRAVE] && c->bravery < cap->bravery && x[EXP_BRAVE] > rng_range(0, 10)) c->bravery += 10;
	if (x[EXP_REACT] && c->reactions < cap->reactions) c->reactions += improve(x[EXP_REACT]);
	if (x[EXP_FIRE] && c->firing < cap->firing) c->firing += improve(x[EXP_FIRE]);
	if (x[EXP_MELEE] && c->melee < cap->melee) c->melee += improve(x[EXP_MELEE]);
	if (x[EXP_THROW] && c->throwing < cap->throwing) c->throwing += improve(x[EXP_THROW]);
	if (x[EXP_BRAVE] || x[EXP_REACT] || x[EXP_FIRE] || x[EXP_MELEE]) {
		if (!s.rank) { s.rank = 1; s.flags |= SF_PROMOTED; }   // RANK_ROOKIE -> SQUADDIE
		grow(&c->tu, cap->tu, 10);
		grow(&c->health, cap->health, 10);
		grow(&c->strength, cap->strength, 10);
		grow(&c->stamina, cap->stamina, 15);
	}
	far_write(a, &s, sizeof s);
}

// Повышения званий по составу — bloot.c st_promotions (банк 40: этот полон)

// Поле за отрядом: трупы и упавшее в бою — на склад базы b (корабля или обороняемой)
static void loot(const debreq_t *q, uint8_t b)
{
	rtab_t ti, ta;
	unit_t u;
	rtab_open(RES_RULE_ITEMS, &ti);
	rtab_open(RES_RULE_ARMORS, &ta);
	for (uint8_t i = q->nsold; i < q->n; i++) {     // трупы
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		// пришелец (и захваченный разумом — FACTION_PLAYER), не мирный; оглушённый — в камеру, если взят (bloot.c)
		if (u.alive || u.faction == FACTION_NEUTRAL || u.type == 0xFFFF || u.armor_rule >= ta.n) continue;
		if (u.hp) {
			uint16_t li = st_live_item(i, u.type);
			if (li != 0xFFFF) { store(b, &ti, li); continue; }
		}
		r_armors_t a;
		uint16_t corpse;
		rtab_get(&ta, u.armor_rule, &a);
		if (!a.corpse_battle.n) continue;
		rtab_tail(&ta, a.corpse_battle.off, &corpse, 2);
		store(b, &ti, corpse);
	}
	for (uint16_t i = 0; i < BI_MAX; i++) {          // упавшее в бою (вещи выбывших)
		bitem_t it;
		if (!dropped(q, i, &it, &ti) || it.item == gv.alien_fuel) continue;   // топливо — bloot.c st_recovery
		store(b, &ti, it.item);
		if (it.ammo != 0xFFFF && it.rounds) store(b, &ti, it.ammo);
	}
}

// Бойцы после боя: прежние повышения забыты, вещи выживших — в раскладку, погибшие — с базы,
// выжившим — опыт
static void crew_after(const debreq_t *q)
{
	for (uint8_t i = 0; i < ST->nsoldiers; i++) {   // прежние повышения забыты (_recentlyPromoted)
		far_t a = FAR(SOLDIER_PAGE, 0) + (uint16_t)i * sizeof(soldier_t) + offsetof(soldier_t, flags);
		uint8_t f = (uint8_t)(far_byte(a) & ~SF_PROMOTED);
		far_write(a, &f, 1);
	}
	bi_save(q->page, q->nsold);                  // вещи выживших — в их раскладку (bitems.c)
	for (uint8_t i = 0; i < q->nsold; i++) {        // погибшие — с базы (killSoldier), выжившие — опыт
		unit_t u;
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		if (u.sol == 0xFF) continue;
		if (!u.alive && !u.hp) soldier_delete(u.sol);
		else post_soldier(&u, i);
	}
}

// Повышения по составу и сколько их показать
static void prom_after(void)
{
	st_promotions();
	for (uint8_t i = 0; i < ST->nsoldiers; i++) {   // кого показать в окне повышений
		soldier_t s;
		far_read(FAR(SOLDIER_PAGE, 0) + (uint16_t)i * sizeof s, &s, sizeof s);
		if (s.base != NONE8 && (s.flags & SF_PROMOTED)) d_prom++;
	}
}

// Оборона базы b (DebriefingState.cpp:914-968, 1319-1537): возмездие региона базы и его НЛО снимаются
// в любом исходе; очки — региону и стране базы; спасена — трофеи на склад, бойцам опыт и повышения;
// потеряна (прервали или отряда нет) — база удаляется с кораблями и людьми (_destroyBase, :1497-1508),
// баз не осталось — поражение (GeoscapeState::time5Seconds :694-697: окно — по OK разбора)
static void base_campaign(const debreq_t *q, uint8_t saved)
{
	uint8_t b = (uint8_t)q->craft;
	geo_t pos = ST->base[b].pos;
	uint8_t r = region_at((uint16_t)((uint32_t)pos.lon >> 16), (int16_t)(pos.lat >> 16));
	if (r != NONE8) retaliation_cancel(r);
	if (saved) loot(q, b);
	crew_after(q);
	add_activity(&pos, d_total, 1);
	if (saved) { prom_after(); return; }
	base_remove(b);
	if (!bases_count()) ST->ending = END_LOSE;
}

// field — поле за отрядом (трофеи), kb — база пришельцев уничтожена
static void campaign(const debreq_t *q, uint8_t alive_x, uint8_t field, uint8_t kb)
{
	uint8_t c = (uint8_t)q->craft;
	craft_t *cr = &ST->craft[c];
	if (cr->type == NONE8) return;
	uint8_t dk = cr->dest_kind, di = cr->dest;
	geo_t pos = cr->pos;
	if (field) loot(q, cr->base);
	if (alive_x) { d_rq = st_reequip(q->page, q->nsold, c, field); d_rqc = c; craft_return(c); }   // груз и техника — со склада заново (bloot.c)                             // returnToBase: цель кораблю меняет — взята раньше
	if (dk == DK_SITE && di < MAX_SITES && ST->site[di].id) { ST->site[di].id = 0; ST->nsites--; }
	if (dk == DK_UFO && di < MAX_UFOS && ST->ufo[di].type != NONE8) {
		if (ST->ufo[di].status == US_LANDED && (q->aborted || !alive_x)) ST->ufo[di].secs = 5;
		else ufo_free(di);
	}
	if (dk == DK_ALIENBASE && kb && di < MAX_ALIEN_BASES) {   // база пришельцев уничтожена (:1104-1137):
		ST->abase[di].id = 0;                    //   её миссии снабжения — без базы (ClearAlienBase)
		for (uint8_t m = 0; m < MAX_MISSIONS; m++) if (ST->mission[m].abase == di) ST->mission[m].abase = NONE8;
	}
	crew_after(q);
	if (!alive_x) {                              // отряд не вернулся: корабль потерян (removeCraft) —
		if (cr->status == CS_OUT && ST->ncraft_out) ST->ncraft_out--;   //   с экипажем и грузом
		craft_lost(c);
	}
	prom_after();
	add_activity(&pos, d_total, 1);
}

// Строки очков — с нуля, если не копятся с прошлых фаз миссии (DEB_ACC)
static void ds_reset(void)
{
	if (DEB_ACC) return;
	cv_n = 0; cv_v = 0;
	for (uint8_t k = 0; k < DS_ALL; k++) { ds[k].str = k < DS_MAX ? ds_str[k] : 0; ds[k].qty = 0; ds[k].score = 0; }
}

// Части НЛО на карте — строки за постоянными (bloot.c st_recovery: подсчёт, склад базы); части
// типа skip (цели миссии) — нет
static void recovery(const debreq_t *q, uint8_t skip)
{
	strow_t r[DS_ALL - DS_MAX];                  // на стеке: память банка 37 банку 40 не видна
	uint8_t n = st_recovery(q->page, q->ufo, q->craft, r, DS_ALL - DS_MAX, skip);
	memcpy(&ds[DS_MAX], r, (uint16_t)n * sizeof r[0]);
}

// Очки по юнитам с i0 и упавшим предметам (prepareDebriefing); success — поле за отрядом; i0 > 0 —
// конец фазы: живые мирные — до итога миссии (cv_n, cv_v)
static void score(const debreq_t *q, uint8_t success, uint8_t i0)
{
	rtab_t tu, ti, ta;
	unit_t u;
	rtab_open(RES_RULE_UNITS, &tu);
	rtab_open(RES_RULE_ITEMS, &ti);
	rtab_open(RES_RULE_ARMORS, &ta);
	st_live_reset(q->craft);                     // места в камерах (bloot.c)
	for (uint8_t i = i0; i < q->n; i++) {
		far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
		uint8_t f = u.faction;                   // сравнения — с копиями (SDCC 4.5)
		if (f == FACTION_NEUTRAL) {              // мирный (:1199-1205, :1291-1302)
			int16_t value = u.type < tu.n ? (int16_t)rtab_word(&tu, u.type, offsetof(r_units_t, value)) : 0;
			if (u.alive || u.hp) {               // жив (оглушённый — тоже): бой проигран — погиб
				if (i0) { cv_n++; cv_v += value; }   // фаза: судьба — по итогу миссии (:1291-1302)
				else if (success) add_stat(D_CIV_OK, value);
				else add_stat(D_CIV_A, -value);
			} else if (u.done) add_stat(D_CIV_X, -value - 2 * (value / 3));   // убит отрядом
			else add_stat(D_CIV_A, -value);
			continue;
		}
		// захваченный разумом пришелец (FACTION_PLAYER) в конце боя — пленный, как оглушённый
		// (оригинал; OpenXcom — allowPsionicCapture: DebriefingState recoverAlien)
		if (i < q->nsold && u.type != 0xFFFF) {     // техника X-COM (bhwp.c): погибла — STR_TANKS_DESTROYED, −value (:1194-1197)
			if (!u.alive && !u.hp) add_stat(D_TANK, u.type < tu.n ? -(int16_t)rtab_word(&tu, u.type, offsetof(r_units_t, value)) : 0);
			continue;
		}
		if (u.alive && (f != FACTION_PLAYER || u.type == 0xFFFF)) continue;
		if (u.type != 0xFFFF) {                  // пришелец; боец под контролем пришельцев — всё равно боец
			int16_t value = u.type < tu.n ? (int16_t)rtab_word(&tu, u.type, offsetof(r_units_t, value)) : 0;
			if (!u.hp) {                             // убит (killedBy FACTION_PLAYER)
				add_stat(D_KILLED, value);
				if (success && u.armor_rule < ta.n) {   // его труп с поля (recoverItems: BT_CORPSE)
					r_armors_t a;
					uint16_t c;
					rtab_get(&ta, u.armor_rule, &a);
					if (a.corpse_battle.n) {
						rtab_tail(&ta, a.corpse_battle.off, &c, 2);
						if (c < ti.n) add_stat(D_CORPSE, (int16_t)rtab_word(&ti, c, offsetof(r_items_t, recovery_points)));
					}
				}
			} else if (success) {                     // оглушён и подобран: в камеру базы или труп (bloot.c)
				int16_t v;
				if (st_live(i, u.type, &v)) add_stat(D_LIVE, v);
				else if (u.armor_rule < ta.n) {
					r_armors_t a;
					uint16_t c;
					rtab_get(&ta, u.armor_rule, &a);
					if (a.corpse_battle.n) {
						rtab_tail(&ta, a.corpse_battle.off, &c, 2);
						if (c < ti.n) add_stat(D_CORPSE, (int16_t)rtab_word(&ti, c, offsetof(r_items_t, recovery_points)));
					}
				}
			}
		} else if (u.type == 0xFFFF && !u.hp) {    // погиб боец
			uint8_t st = 0;
			rtab_t ts;
			if (u.sol != 0xFF) far_read(FAR(SOLDIER_PAGE, 0) + (uint16_t)u.sol * sizeof(soldier_t) + offsetof(soldier_t, type), &st, 1);
			int16_t value = rtab_open(RES_RULE_SOLDIERS, &ts) && st < ts.n ? (uint8_t)rtab_word(&ts, st, offsetof(r_soldiers_t, value)) : 20;
			add_stat(u.done == U_MIA ? D_MIA : D_XKIA, -value);   // оставлен при прерывании — пропал
		}
	}
	if (success)                                 // упавшее в бою (вещи выбывших; не груз корабля и не
		for (uint16_t i = 0; i < BI_MAX; i++) {  //   трупы — те по убитым): их recoveryPoints
			bitem_t b;
			if (!dropped(q, i, &b, &ti) || b.item == gv.alien_fuel) continue;   // топливо — своей строкой (bloot.c)
			int16_t rp = (int16_t)rtab_word(&ti, b.item, offsetof(r_items_t, recovery_points));
			if (rp) add_stat(D_ART, rp);
		}
}

// Конец фазы (BattlescapeGenerator::nextStage): пришельцы и мирные фазы, упавшее — в итог (бойцы —
// в конце миссии); won — пришельцы перебиты: трофеи — на склад (takeHomeGuaranteed)
void deb_stage(const debreq_t *q, uint8_t won) __banked
{
	ds_reset();
	score(q, won, q->nsold);
	if (won && q->craft < MAX_CRAFTS && ST->craft[(uint8_t)q->craft].type != NONE8) loot(q, ST->craft[(uint8_t)q->craft].base);
	DEB_ACC = 1;
}

void deb_start(const debreq_t *q) __banked
{
	unit_t u;
	uint8_t alive_x = 0;
	ds_reset();
	DEB_ACC = 0;
	for (uint8_t i = 0; i < q->nsold; i++) {
		far_t a = UNITS_FAR + (uint16_t)i * sizeof u;
		far_read(a, &u, sizeof u);
		// прервали: живой (и оглушённый) не в корабле и не в зоне выхода — пропал без вести
		// (DebriefingState.cpp:1209-1273: killSoldier, минус value)
		if (q->aborted && (u.alive || u.hp) && st_zone(q->page, i) == 1) {
			u.alive = 0; u.hp = 0; u.done = U_MIA;
			far_write(a, &u, sizeof u);
		}
		if (u.alive) alive_x++;
	}
	uint8_t field = !q->aborted && alive_x;      // поле за отрядом: трофеи, мирные спасены (:1291-1302)
	uint8_t obj = ex_obj() & OB_ALL;             // allObjectivesDestroyed (bexpl.c)
	// успех (:806): не прервали или снесли цели; отряд не вернулся (lostCraft :1305-1318) — провал
	uint8_t success = alive_x && (!q->aborted || obj);
	uint8_t bd = (q->craft & 0xFF00) == 0x8000;  // оборона базы: прервали или отряда нет — база потеряна (:1319-1326)
	if (bd) success = field;
	score(q, field, 0);
	if (cv_n) {                                  // живые мирные прошлых фаз — по итогу всей миссии
		if (field) { ds[D_CIV_OK].qty += cv_n; ds[D_CIV_OK].score += cv_v; }
		else { ds[D_CIV_A].qty += cv_n; ds[D_CIV_A].score -= cv_v; }
	}
	if (bd ? !success : !alive_x) {              // отряд не вернулся: корабль потерян — минус crafts.score;
		rtab_t tc;                               //   база потеряна — все её корабли
		rtab_open(RES_RULE_CRAFTS, &tc);
		for (uint8_t c = 0; c < MAX_CRAFTS; c++) {
			uint8_t ct = ST->craft[c].type;
			if (bd ? ct == NONE8 || ST->craft[c].base != (uint8_t)q->craft : c) continue;
			if (!bd) ct = q->craft < MAX_CRAFTS ? ST->craft[(uint8_t)q->craft].type : NONE8;
			add_stat(D_CRAFT, ct < tc.n ? -(int16_t)rtab_word(&tc, ct, offsetof(r_crafts_t, score)) : 0);
		}
	}
	uint8_t ab = q->craft < MAX_CRAFTS && ST->craft[(uint8_t)q->craft].dest_kind == DK_ALIENBASE;   // цель — база пришельцев
	uint8_t kb = ab && (field || obj);           // база уничтожена (:1104-1137)
	// Цели миссии — строки развёртывания с очками (:822-833): база пришельцев уничтожена —
	// objectiveComplete (:1127-1130); прочие (не НЛО): успех — objectiveComplete (escapeType нет —
	// одна, :1343-1365), провал (не потеря корабля) — objectiveFailed (:1424-1432)
	int8_t ot = -1;
	rtab_t td;
	d_cut = 0;
	if (q->dep != 0xFFFF && rtab_open(RES_RULE_ALIENDEPLOYMENTS, &td) && q->dep < td.n) {
		r_alienDeployments_t d;
		rtab_get(&td, q->dep, &d);
		ot = d.objective_type;
		d_cut = q->aborted ? d.abort_cut : alive_x ? d.win_cut : d.lose_cut;
		ds[D_OBJ_OK].str = d.objective_complete_str;
		ds[D_OBJ_NO].str = d.objective_failed_str;
		uint8_t k = 0xFF;
		if (ab) { if (kb) k = D_OBJ_OK; }
		else if (!q->ufo) k = success ? D_OBJ_OK : alive_x ? D_OBJ_NO : 0xFF;
		if (k != 0xFF && ds[k].str != NOSTR)
			add_stat(k, k == D_OBJ_OK ? d.objective_complete_score : d.objective_failed_score);
	}
	if (bd) d_title = success ? STR_BASE_IS_SAVED : STR_BASE_IS_LOST;
	else if (success) d_title = q->ufo ? STR_UFO_IS_RECOVERED : ab ? STR_ALIEN_BASE_DESTROYED : STR_ALIENS_DEFEATED;
	else if (!alive_x) d_title = STR_CRAFT_IS_LOST;
	else d_title = q->ufo ? STR_UFO_IS_NOT_RECOVERED : ab ? STR_ALIEN_BASE_STILL_INTACT : STR_TERROR_CONTINUES;
	if (field) recovery(q, (uint8_t)ot);         // части НЛО: поле за отрядом (не прервали), кроме целей
	ds_n = 0;                                    // ненулевые строки — подряд в начало
	d_total = 0;
	for (uint8_t k = 0; k < DS_ALL; k++) {
		if (!ds[k].qty) continue;
		d_total += ds[k].score;
		ds[ds_n++] = ds[k];
	}
	d_page = d_prom = d_rq = 0;
	if (q->craft < MAX_CRAFTS) campaign(q, alive_x, field, kb);
	else if (bd) base_campaign(q, success);
	uint8_t c = d_cut;
	if (c) ST->ending = c == 1 ? END_WIN : END_LOSE;   // setEnding (:2082-2089)
}

uint8_t deb_cut(void) __banked
{
	uint8_t c = d_cut;
	if (!c) return 0;
	d_cut = 0;
	st_ironsave();                               // игра кончилась — Ironman сохраняется (:2091-2095)
	cut_play(c == 1 ? CUT_WIN : CUT_LOSE, SCR_STATISTICS);   // CutsceneState, разбора нет
	return 1;
}

// k-й повышенный солдат (порядок записей), #FF — нет
static uint8_t prom_nth(uint8_t k, soldier_t *s)
{
	for (uint8_t i = 0; i < ST->nsoldiers; i++) {
		far_read(FAR(SOLDIER_PAGE, 0) + (uint16_t)i * sizeof *s, s, sizeof *s);
		if (s->base == NONE8 || !(s->flags & SF_PROMOTED)) continue;
		if (!k--) return i;
	}
	return 0xFF;
}

uint8_t deb_get(uint8_t id, sdef_t *s, wdef_t *w) __banked
{
	(void)id;
	if (d_page == 2) {                              // CannotReequipState (CannotReequipState.cpp:38-92)
		static const wdef_t rq[] = {
			WIN(0, 0, 320, 200, UI_EL_WINDOW),
			BTN(100, 174, 120, 18, UI_EL_BUTTON, STR_OK, A_CUSTOM, 1, ENT),
			TXT(50, 8, 220, 32, UI_EL_HEADING, STR_NOT_ENOUGH_EQUIPMENT_TO_FULLY_RE_EQUIP_SQUAD, TC | TW | BIG),
			TXT(10, 50, 142, 9, UI_EL_TEXT, STR_ITEM, 0),
			TXT(152, 50, 88, 9, UI_EL_TEXT, STR_QUANTITY_UC, 0),
			TXT(218, 50, 74, 9, UI_EL_TEXT, STR_CRAFT, 0),
			LST(8, 58, 288, 112, UI_EL_LIST, 5, 0),
			HOT(0, 0, 0, 0, A_CUSTOM, 1, ESC),          // keyCancel — тоже OK
		};
		memcpy(w, rq, sizeof rq);
		s->ui = UI_SCR_CANNOTREEQUIP;
		s->palui = 0xFF;
		s->bg = RES_BACK01_SCR;
		s->flags = 0;
		s->n = sizeof rq / sizeof rq[0];
		return 1;
	}
	if (d_page) {                                   // PromotionsState (PromotionsState.cpp:39-96)
		static const wdef_t prom[] = {
			WIN(0, 0, 320, 200, UI_EL_WINDOW),
			BTN(16, 176, 288, 16, UI_EL_BUTTON, STR_OK, A_CUSTOM, 1, ENT),
			TXT(10, 8, 300, 17, UI_EL_HEADING, STR_PROMOTIONS, TC | BIG),
			TXT(16, 32, 114, 9, UI_EL_TEXT, STR_NAME, 0),
			TXT(130, 32, 90, 9, UI_EL_TEXT, STR_NEW_RANK, 0),
			TXT(220, 32, 80, 9, UI_EL_TEXT, STR_BASE, 0),
			LST(8, 40, 288, 128, UI_EL_LIST, 4, 0),
			HOT(0, 0, 0, 0, A_CUSTOM, 1, ESC),          // keyCancel — тоже OK
		};
		memcpy(w, prom, sizeof prom);
		s->ui = UI_SCR_PROMOTIONS;
		s->palui = 0xFF;
		s->bg = RES_BACK01_SCR;
		s->flags = 0;
		s->n = sizeof prom / sizeof prom[0];
		return 1;
	}
	static const wdef_t fixed[] = {
		WIN(0, 0, 320, 200, UI_EL_WINDOW),
		TXT(16, 8, 300, 17, UI_EL_HEADING, DYN(0), BIG),
		TXT(16, 24, 180, 9, UI_EL_TEXT, STR_LIST_ITEM, 0),
		TXT(200, 24, 60, 9, UI_EL_TEXT, STR_QUANTITY_UC, TR),
		TXT(270, 24, 55, 9, UI_EL_TEXT, STR_SCORE, 0),
		LST(16, 32, 290, 80, UI_EL_LIST, 1, 0),
		LST(16, 37, 290, 9, UI_EL_TOTALS, 2, 0),
		TXT(64, 180, 200, 9, UI_EL_TEXT, DYN(3), 0),
		BTN(16, 180, 40, 12, UI_EL_BUTTON, STR_OK, A_CUSTOM, 1, ENT),
		HOT(0, 0, 0, 0, A_CUSTOM, 1, ESC),          // keyCancel — тоже OK
	};
	memcpy(w, fixed, sizeof fixed);
	w[5].h = ds_n ? ds_n * 8 : 8;
	w[6].y = 32 + ds_n * 8 + 5;                     // _lstTotal — под списком
	s->ui = UI_SCR_DEBRIEFING;
	s->palui = 0xFF;
	s->bg = RES_BACK01_SCR;
	s->flags = 0;
	s->n = sizeof fixed / sizeof fixed[0];
	return 1;
}

void deb_text(uint8_t id, uint8_t slot, uint8_t row, char *buf) __banked
{
	(void)id;
	buf[0] = 0;
	if (slot == 4) {                                // повышенные: имя, новое звание, база
		if (row == LIST_COLS) {
			static const uint8_t cs[] = { 114, 90, 84 }, ca[] = { 0, 0, 0 };
			list_cols(buf, 3, cs, ca);
			return;
		}
		soldier_t s;
		if (prom_nth(row, &s) == 0xFF) return;
		memcpy(buf, s.name, SOLDIER_NAME);
		buf[SOLDIER_NAME] = 0;
		strcat(buf, "\t");
		str_copy(rank_str[s.rank < 6 ? s.rank : 0], buf + strlen(buf), 30);
		strcat(buf, "\t");
		if (s.base < MAX_BASES) {
			uint8_t l = (uint8_t)strlen(buf);
			memcpy(buf + l, ST->base[s.base].name, NAME_LEN);
			buf[l + NAME_LEN] = 0;
		}
		return;
	}
	if (slot == 5) {                                // недостача: предмет, сколько, корабль (setColumns(3, 162, 46, 80), margin 2)
		if (row == LIST_COLS) {
			static const uint8_t cs[] = { 162, 46, 80 }, ca[] = { 0, 0, 0 };
			list_cols(buf, 3, cs, ca);
			return;
		}
		st_rq_row(row, d_rqc, buf);             // breeq.c (список — там же)
		return;
	}
	if (slot == 0) { str_copy(d_title, buf, 64); return; }
	if (slot == 3) {                                // STR_RATING {0}
		uint16_t r = d_total <= -200 ? STR_RATING_TERRIBLE : d_total <= 0 ? STR_RATING_POOR
			: d_total <= 200 ? STR_RATING_OK : d_total <= 500 ? STR_RATING_GOOD : STR_RATING_EXCELLENT;
		char a[24];
		str_copy(r, a, sizeof a);
		str_fmt(buf, str_get(STR_RATING), a, "");
		return;
	}
	if (row == LIST_COLS) {
		static const uint8_t cs[] = { 224, 30, 64 }, ct[] = { 254, 64 }, ca[] = { LC_DOT, LC_DOT, 0 };
		if (slot == 1) list_cols(buf, 3, cs, ca);
		else list_cols(buf, 2, ct, ca);
		return;
	}
	if (slot == 2) {                                // STR_TOTAL_UC .... итог
		str_copy(STR_TOTAL_UC, buf, 48);
		strcat(buf, "\t");
		fmt_num(buf + strlen(buf), d_total, 0);
		return;
	}
	if (row >= ds_n) return;
	str_copy(ds[row].str, buf, 64);                 // количество и очки — вторым цветом (TOK_COLOR_FLIP)
	strcat(buf, "\t\x01");
	fmt_num(buf + strlen(buf), ds[row].qty, 0);
	strcat(buf, "\x01\t\x01");
	fmt_num(buf + strlen(buf), ds[row].score, 0);
}

uint8_t deb_rows(uint8_t id, uint8_t slot) __banked
{
	(void)id;
	return slot == 1 ? ds_n : slot == 2 ? 1 : slot == 4 ? d_prom : slot == 5 ? d_rq : 0;
}

uint8_t deb_event(uint8_t id, uint8_t ev, uint8_t arg) __banked
{
	(void)id;
	// пленный, а камер нет — ErrorMessageState над разбором (DebriefingState::init :641-645, цвета debriefing)
	if (ev == EVT_OPEN && !d_page && st_live_none()) {
		str_copy(STR_ALIEN_DIES_NO_ALIEN_CONTAINMENT_FACILITY, ui_msg, sizeof ui_msg);
		ui_err_deb = 1;
		ui_request = SCR_ERROR;
	}
	if (ev == EVT_BUTTON && arg == 1) {
		// btnOkClick: были повышения — окно PromotionsState, потом — назад на геоскейп (бой закрывается)
		uint8_t e = ST->ending;
		// недостача груза — CannotReequipState (лёг на стек позже повышений — показывается раньше)
		if (!d_page && d_rq) { d_page = 2; UI_GO(A_REDRAW, 0); }
		else if (d_page != 1 && d_prom) { d_page = 1; UI_GO(A_REDRAW, 0); }
		else if (e == END_LOSE) { st_ironsave(); UI_GO(A_POP_PUSH, SCR_REPORT_FAILED); }   // последняя база потеряна
		else UI_GO(A_POP2, 0);
	}
	return 0;
}
