;; Банк 41 (blight.c): переменные света с начальным значением. Память банка (__at) загрузчик SPG не
;; пишет — там мусор после включения, — а эти байты лежат в коде банка и приходят из SPG. Страница —
;; ОЗУ, писать в них можно. Сценарии ставят тень отладочного боя: poke _lt_world N (0..15).

	.module blight_s
	.optsdcc -mz80 sdcccall(1)

	.globl	_lt_world, _lt_pers, _lt_pg

	.area	_BANK41

_lt_world::	.db	0		; тень места миссии с глобуса (BattlescapeGenerator::_worldShade = 0)
_lt_pers::	.db	1		; TileEngine::_personalLighting (TileEngine.cpp:56)
_lt_pg::	.db	0xFF		; страница карты света — PG_NONE
