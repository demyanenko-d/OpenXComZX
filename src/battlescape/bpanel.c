// Панель боя из юнита (банк 42): bhud_t для hud_draw (bhud.c, банк 33) по выбранному юниту —
// вынесено из экрана боя (scr_battle.c draw_panel): банк 31 полон. Юниты — дальним доступом (UNITS_FAR).
#include <stdint.h>
#include "far.h"
#include "units.h"
#include "bview.h"
#include "bhud.h"
#include "bproj.h"

void bp_panel(uint8_t nsold, uint8_t i, uint8_t reserve, uint8_t res_kneel, uint8_t page) __banked
{
	bhud_t p;
	unit_t u;
	far_read(UNITS_FAR + (uint16_t)i * sizeof u, &u, sizeof u);
	p.on = nsold && u.alive;
	p.level = bv_level();
	p.tu = u.tu; p.tu_max = u.tu_max; p.en = u.en; p.en_max = u.en_max;
	p.hp = u.hp; p.hp_max = u.hp_max; p.stun = u.stun; p.mor = u.mor;
	p.sol = u.sol; p.unit = i; p.kneel = u.kneel;
	p.reserve = reserve; p.res_kneel = res_kneel;
	p.page = page;
	hud_draw(&p);
}
