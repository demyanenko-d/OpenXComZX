// Звуковые эффекты: запуск (банк 12, рядом с музыкой). Вывод — кадровое прерывание (sfx_s.s): оно
// каждый кадр берёт у активных каналов по 3 байта из страницы эффектов и пишет регистры AY.
// Здесь — выбор чипа по режиму звука и канала под новый звук.
//
// Режимы (11_sound.md): музыка OPL3 — эффекты на весь AY (чип 0, три канала); один AY — канал C у
// музыки (микшер берётся с чипа); два AY — второй чип; два YM2203 — SSG-часть первого (FM включён).
// Пакет SFX.PAK вшит в SPG одной страницей перед GEO.PAK и в бою остаётся на месте (res.h GEO_PACK).
#include <stdint.h>
#include "res.h"
#include "res_ids.h"
#include "far.h"
#include "game.h"
#include "sfx.h"
#include "tsconf.h"

// Переменные прерывания (Win0, область _MUSIC: писать их могут только ядро и банк 12)
extern uint8_t sfx_ch[12];               // по каналу: адрес в Win3 (2), осталось кадров, страница
extern uint8_t sfx_act, sfx_page, sfx_sel, sfx_shared;

// Память банка 12 за состоянием музыки (music.c mus_t с #BF00 — меньше #F0 байт): глубина боя и
// канал, к которому тянется следующий звук (панорама)
static uint8_t __at(0xBFF0) depth;     // SavedBattleGame::getDepth: 0 — суша (у TFTD набор BATTLE.CAT)
static uint8_t __at(0xBFF1) pref;      // канал по панораме (sfx_at), #FF — любой
extern int16_t cam_x;                  // камера боя (bview.c, Win1)

// Запрет прерываний на время правки каналов. Не критическая секция SDCC: та берёт прежнее состояние из P/V
// после ld a,i, а у Z80 (NMOS; Unreal это повторяет — op_ed.cpp) прерывание, принятое прямо на ld a,i, даёт
// P/V = 0, и прерывания остаются выключенными навсегда — бой зависал в ожидании кадра (HALT при DI,
// 2026-12-11, bat_civ). Обход: P/V = 0 — прочитать ещё раз (прерывание только что обслужено, следующее не
// совпадёт). crit_in: A = 1, если были включены; crit_out(A): включить, если были
static uint8_t crit_in(void) __naked
{
	__asm
	ld	a, i
	jp	pe, 1$
	ld	a, i
1$:	di
	ld	a, #0
	ret	po
	inc	a
	ret
	__endasm;
}

static void crit_out(uint8_t on) __naked
{
	(void)on;
	__asm
	or	a, a
	ret	z
	ei
	ret
	__endasm;
}

static void quiet(void)
{
	uint8_t ie = crit_in();
	{
		sfx_act = 0;
		AY_ADDR = sfx_sel;
		for (uint8_t k = 0; k < 3; k++) {
			if (sfx_shared && k != 2) continue;
			AY_ADDR = 8 + k;
			AY_DATA = 0;
		}
	}
	crit_out(ie);
}

void sfx_init(void) __banked
{
	res_t r;
	sfx_act = 0;
	sfx_page = res_find(RES_SFX, &r) ? FAR_PAGE(r.phys) : 0;
	uint8_t m = opt.sound;
	sfx_shared = m == SND_AY;
	sfx_sel = m == SND_2AY ? 0xFF : m == SND_2YM ? 0xF8 : 0xFE;
	quiet();
}

void sfx_stop(void) __banked
{
	quiet();
}

void sfx_play(uint8_t set, int16_t id) __banked
{
	res_t r;
	uint8_t want = pref;
	pref = 0xFF;
	if (!opt.sfx || id < 0 || !sfx_page || !res_find(RES_SFX, &r) || set >= far_byte(r.phys)) return;
	uint16_t so = far_word(r.phys + 1 + set * 2);
	if (!so || (uint16_t)id >= far_byte(r.phys + so)) return;
	uint16_t o = far_word(r.phys + so + 1 + (uint16_t)id * 2);
	if (!o) return;
	// звук — голоса (SoundFx.cs: u8 голосов; голос — u8 кадров и кадры), каждый — на свой канал: первый — по
	// панораме, если свободен, иначе свободный или тот, которому осталось меньше всех; общий AY — только
	// канал C и только первый голос
	far_t v = r.phys + o;
	uint8_t nv = far_byte(v++), taken = 0;
	for (uint8_t i = 0; i < nv; i++) {
		uint8_t n = far_byte(v);
		far_t d = v + 1;
		v = d + (uint16_t)n * 3;
		uint8_t k = 2;
		if (sfx_shared) { if (i) break; }
		else {
			k = 0xFF;
			if (!i && want < 3 && !(sfx_act & (1 << want))) k = want;
			else {
				uint8_t best = 0xFF;
				for (uint8_t c = 0; c < 3; c++) {
					if (taken & (1 << c)) continue;
					uint8_t left = (sfx_act & (1 << c)) ? sfx_ch[c * 4 + 2] : 0;
					if (left < best) { best = left; k = c; }
				}
			}
			if (k == 0xFF) break;
		}
		taken |= (uint8_t)(1 << k);
		uint16_t at = 0xC000 | FAR_OFFS(d);
		uint8_t pg = FAR_PAGE(d);
		{
			uint8_t ie = crit_in();
			sfx_ch[k * 4] = (uint8_t)at;
			sfx_ch[k * 4 + 1] = (uint8_t)(at >> 8);
			sfx_ch[k * 4 + 2] = n;
			sfx_ch[k * 4 + 3] = pg;
			sfx_act |= (uint8_t)(1 << k);
			crit_out(ie);
		}
	}
}

static uint8_t bset(void) { return res_game() == 2 && depth ? SFX_BATTLE2 : SFX_BATTLE; }

void sfx_depth(uint8_t d) __banked
{
	depth = d;
	pref = 0xFF;
}

uint8_t bat_depth(void) __banked
{
	return depth;
}

// Map::getSoundAngle: x клетки на экране относительно середины — у нас канал AY со стереорасстановкой
// ABC (Unreal.ini Stereo=ABC, у ZX Evolution так же): левая треть экрана — A, средняя — B, правая — C
void sfx_at(uint8_t x, uint8_t y) __banked
{
	int16_t sx = ((int16_t)x - y) * 16 + 16 + cam_x;
	pref = sx < 107 ? 0 : sx < 213 ? 1 : 2;
}

void sfx_bat(int16_t id) __banked
{
	sfx_play(bset(), id);
}

void sfx_batc(uint8_t k) __banked
{
	sfx_const(bset(), k);
}

void sfx_batk(uint8_t k, uint8_t add) __banked
{
	res_t r;
	if (!res_find(RES_SFXCONST, &r) || k >= r.a) return;
	uint8_t id = far_byte(r.phys + k);
	if (id != 0xFF) sfx_play(bset(), (int16_t)id + add);
}

void sfx_const(uint8_t set, uint8_t k) __banked
{
	res_t r;
	if (!res_find(RES_SFXCONST, &r) || k >= r.a) return;
	uint8_t id = far_byte(r.phys + k);
	if (id != 0xFF) sfx_play(set, id);
}
