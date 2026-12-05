;; Банк 41 (blight.c): переменные света с начальным значением. Память банка (__at) загрузчик SPG не
;; пишет — там мусор после включения, — а эти байты лежат в коде банка и приходят из SPG. Страница —
;; ОЗУ, писать в них можно. Сценарии ставят тень отладочного боя: poke _lt_world N (0..15).
;;
;; Кэш затенённых кадров (Ф2, 25 §4.2): sh_get — место затенённой копии кадра для блита вида (зовёт
;; scr_battle_s.s shade прямо из dl_blit, на каждый кадр клетки с тенью), sh_run — затенение байтов
;; таблицей (из blight.c sh_fill).

	.module blight_s
	.optsdcc -mz80 sdcccall(1)

	.globl	_lt_world, _lt_pers, _lt_pg
	.globl	_sh_get, b_sh_get, _sh_run, _pg_map3, _lt_add, _lt_put, _lt_map

b_sh_get	= 41

SH_HPG	= 0x21			; map.h SHADE_PAGE: хэш-таблица, 2048 записей по 8 байт
SH_DLAST = 0x2F			; SHADE_LAST: последняя страница кадров
SH_CMAX	= 1400			; записей не больше (таблица заполнена меньше чем на 70 %)
SH_QMAX	= 384			; очередь на затенение (blight.c SH_Q, по 4 байта, #B000–#B5FF)
LT_NN	= 0xBF30		; blight.c: lt_nn
LT_J0	= 0xBF31		;   lt_j0
LT_JMIN	= 0xBF32		;   lt_jmin
LT_JMAX	= 0xBF33		;   lt_jmax
LT_CH	= 0xBF34		; lt_put: сменившихся
LT_Z	= 0xBF35		; blight.c lt_z: этаж для крыш (#FF — без крыш)
LT_CNT	= 0xBF38		; lt_map: осталось клеток
LT_SO	= 0xBE00		; blight.c lt_so: тень ·16 по свету (с #BE10 — под крышей)
RL_F	= 0xBD00		; blight.c rl_f: крыши ряда
SH_Q	= 0xB000
SH_QN	= 0xBF10		; blight.c: sh_qn
SH_CNT	= 0xBF12		;   sh_cnt
SH_PG	= 0xBF14		;   sh_pg
SH_OFF	= 0xBF15		;   sh_off
SH_OVF	= 0xBF17		;   sh_ovf
SH_MISS	= 0xBF1A		;   sh_miss
SH_W3	= 0xBF1C		; страница Win3 вызывающего
SH_TH	= 0xBF1D		;   sh_th
SH_RP	= 0xBF1E		; ответ: страница
SH_KP	= 0xBF1F		; ключ: страница источника

	.area	_BANK41

_lt_world::	.db	0		; тень места миссии с глобуса (BattlescapeGenerator::_worldShade = 0)
_lt_pers::	.db	1		; TileEngine::_personalLighting (TileEngine.cpp:56)
_lt_pg::	.db	0xFF		; страница карты света — PG_NONE

;; sh_get — свой вход (зовут через ___sdcc_bcall_ehl, он сохраняет BC, D, IX, IY): B — страница
;; источника кадра, IX — смещение в ней, IY — строк (старший) и DMALEN (младший), D — тень 1..16.
;; Ответ: A — страница затенённой копии (0 — нет места: рисовать без тени), HL — смещение.
;; Запись таблицы: [0] страница, [1..2] смещение источника, [3] тень (0 — пусто), [4] страница,
;; [5..6] смещение копии. Промах — место в страницах SH_HPG+1..SH_DLAST подряд, запись и очередь
;; (копию сделает sh_fill после сборки списка, до его прогона). Не хватило — SH_OVF: список вида
;; соберут заново на чистом кэше.
_sh_get::
	push	iy
	pop	hl
	ld	a, h
	or	a, a
	ret	z				; пустой кадр (A = 0)
	ld	a, b
	ld	(SH_KP), a
	ld	a, #SH_HPG
	call	_pg_map3			; портит HL, E, BC
	ld	(SH_W3), a
	ld	a, (SH_KP)
	ld	b, a
	ld	c, d				; C — тень
	push	ix
	pop	de				; DE — смещение источника
	;; номер записи: ((смещение ^ страница·256) >> 1) ^ тень·32, 11 бит
	ld	h, d
	ld	l, e
	ld	a, h
	xor	a, b
	ld	h, a
	srl	h
	rr	l
	ld	a, c
	rrca
	rrca
	rrca
	xor	a, l
	ld	l, a
	ld	a, h
	xor	a, c
	and	a, #7
	ld	h, a
	add	hl, hl
	add	hl, hl
	add	hl, hl
	ld	a, h
	or	a, #0xC0
	ld	h, a
pr:	inc	hl
	inc	hl
	inc	hl
	ld	a, (hl)				; тень записи
	or	a, a
	jr	z, miss
	cp	a, c
	jr	nz, n3
	dec	hl
	ld	a, (hl)
	cp	a, d
	jr	nz, n2
	dec	hl
	ld	a, (hl)
	cp	a, e
	jr	nz, n1
	dec	hl
	ld	a, (hl)
	cp	a, b
	jr	z, hit
	jr	n0
n3:	dec	hl
n2:	dec	hl
n1:	dec	hl
n0:	ld	a, l				; следующая запись (за последней — первая)
	add	a, #8
	ld	l, a
	jr	nc, pr
	inc	h
	jr	nz, pr
	ld	h, #0xC0
	jr	pr
hit:	ld	de, #4
	add	hl, de
	ld	a, (hl)
	inc	hl
	ld	e, (hl)
	inc	hl
	ld	d, (hl)
	ex	de, hl
	jp	done
miss:	ld	a, (SH_OVF)
	or	a, a
	jp	nz, fail			; уже переполнен — список всё равно соберут заново
	push	hl				; запись + 3
	push	de				; смещение источника
	ld	hl, (SH_CNT)
	ld	de, #SH_CMAX
	or	a, a
	sbc	hl, de
	jp	nc, ovf
	ld	hl, (SH_QN)
	ld	de, #SH_QMAX
	or	a, a
	sbc	hl, de
	jp	nc, ovf
	push	iy				; размер: (DMALEN + 1) · 2 · строк
	pop	hl
	ld	a, h
	ld	h, #0
	inc	hl
	add	hl, hl
	ex	de, hl
	ld	hl, #0
1$:	add	hl, de
	dec	a
	jr	nz, 1$
	ex	de, hl				; DE — размер
	ld	hl, (SH_OFF)
	push	hl
	add	hl, de
	ld	a, h
	cp	a, #0x40
	jr	c, 2$
	jr	nz, 3$
	ld	a, l
	or	a, a
	jr	z, 2$
3$:	pop	hl				; не влезает — следующая страница
	ld	a, (SH_PG)
	inc	a
	cp	a, #SH_DLAST + 1
	jr	nc, ovf
	ld	(SH_PG), a
	ld	hl, #0
	push	hl
	ex	de, hl
2$:	ld	(SH_OFF), hl			; конец занятого
	pop	de				; DE — место копии
	pop	ix				; смещение источника
	pop	hl				; запись + 3
	ld	(hl), c				; тень
	inc	hl
	ld	a, (SH_PG)
	ld	(hl), a
	inc	hl
	ld	(hl), e
	inc	hl
	ld	(hl), d
	ld	a, l
	sub	a, #6
	ld	l, a				; начало записи
	ld	(hl), b
	push	ix
	pop	bc
	inc	hl
	ld	(hl), c
	inc	hl
	ld	(hl), b
	dec	hl
	dec	hl
	push	de				; ответ — место копии
	ex	de, hl				; DE — запись
	ld	hl, (SH_QN)			; в очередь: запись, DMALEN, строк
	push	hl
	inc	hl
	ld	(SH_QN), hl
	pop	hl
	add	hl, hl
	add	hl, hl
	ld	bc, #SH_Q
	add	hl, bc
	ld	(hl), e
	inc	hl
	ld	(hl), d
	inc	hl
	push	iy
	pop	bc
	ld	(hl), c
	inc	hl
	ld	(hl), b
	ld	hl, (SH_CNT)
	inc	hl
	ld	(SH_CNT), hl
	ld	hl, (SH_MISS)
	inc	hl
	ld	(SH_MISS), hl
	pop	hl
	ld	a, (SH_PG)
done:	push	hl
	ld	(SH_RP), a
	ld	a, (SH_W3)
	call	_pg_map3
	ld	a, (SH_RP)
	pop	hl
	ret
ovf:	pop	de
	pop	hl
	ld	a, #1
	ld	(SH_OVF), a
fail:	ld	a, (SH_W3)
	call	_pg_map3
	xor	a, a
	ret

;; void sh_run(uint8_t *p /*HL*/, uint16_t n /*DE*/) — n байт с p через таблицу тени (старший байт —
;; SH_TH): StandardShade (Surface.cpp:942-952) одним чтением таблицы на точку
_sh_run::
	ld	a, d
	or	a, e
	ret	z
	ld	b, e
	ld	a, e
	or	a, a
	ld	a, d
	jr	z, 1$
	inc	a
1$:	ld	c, a
	ld	a, (SH_TH)
	ld	d, a
2$:	ld	e, (hl)
	ld	a, (de)
	ld	(hl), a
	inc	hl
	djnz	2$
	dec	c
	jr	nz, 2$
	ret

;; void lt_map(uint8_t *dst /*HL*/, const uint8_t *src /*DE*/) — тень ·16 клеток ряда по свету src[i]
;; (0..15): таблица LT_SO, под крышей (крыша ряда RL_F[i] > LT_Z) — LT_SO + 16; LT_NN штук
_lt_map::
	push	ix
	ld	ix, #RL_F
	ld	a, (LT_NN)
	ld	(LT_CNT), a
1$:	ld	a, (de)				; свет
	ld	c, a
	ld	a, (LT_Z)
	cp	a, 0 (ix)			; этаж − крыша: перенос — под крышей
	jr	nc, 2$
	ld	a, c
	add	a, #16
	ld	c, a
2$:	ld	b, #0xBE			; LT_SO >> 8
	ld	a, (bc)
	ld	(hl), a
	inc	hl
	inc	de
	inc	ix
	ld	a, (LT_CNT)
	dec	a
	ld	(LT_CNT), a
	jr	nz, 1$
	pop	ix
	ret

;; void lt_add(uint8_t *dst /*HL*/, const uint8_t *src /*DE*/) — dst[i] = max(dst[i], src[i]), LT_NN
;; штук (Tile::addLight: свет клетки — наибольший)
_lt_add::
	ld	a, (LT_NN)
	ld	b, a
1$:	ld	a, (de)
	cp	a, (hl)
	jr	c, 2$
	ld	(hl), a
2$:	inc	hl
	inc	de
	djnz	1$
	ret

;; uint8_t lt_put(uint8_t *fog /*HL*/, const uint8_t *s /*DE*/) — тени ·16 ряда (s, LT_NN штук) в
;; старшие тетрады байтов тумана; ответ — сколько сменилось, крайние номера (LT_J0 + i) — LT_JMIN,
;; LT_JMAX. Новый байт: ((s ^ b) & #F0) ^ b — тетрада тени из s, младшая из тумана
_lt_put::
	ld	a, (LT_NN)
	ld	b, a
	ld	a, (LT_J0)
	ld	c, a
	xor	a, a
	ld	(LT_CH), a
1$:	ld	a, (de)
	xor	a, (hl)
	and	a, #0xF0
	jr	z, 3$
	xor	a, (hl)
	ld	(hl), a
	ld	a, (LT_CH)
	inc	a
	ld	(LT_CH), a
	dec	a
	jr	nz, 2$
	ld	a, c
	ld	(LT_JMIN), a
2$:	ld	a, c
	ld	(LT_JMAX), a
3$:	inc	hl
	inc	de
	inc	c
	djnz	1$
	ld	a, (LT_CH)
	ret
