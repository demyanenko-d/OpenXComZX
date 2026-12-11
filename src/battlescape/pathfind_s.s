;; Банк 30: волна поиска пути (pathfind.c pf_find) — цикл очереди на ассемблере. Тот же порядок
;; и те же проверки, что у прежнего цикла на C (Беллман–Форд с очередью: соседи по направлениям 0..7,
;; окно bx0..bx1 / by0..by1, этаж после шага — ступени вверх и падение вниз, цена входа из слепка,
;; наискось — в полтора раза, бюджет, стены между клетками — тройки blk), поэтому таблицы цены и
;; «откуда» выходят байт в байт те же. Клетки чужого этажа — C (pf_cfar: карта и cell_pack).
;; Рабочая страница — в Win3 (#C000): цена #C000, откуда #D000, слепок #E000, очередь #F000
;; (pathfind.h PF_*), номер клетки окна — y * 64 + x.

	.module pathfind_s
	.optsdcc -mz80 sdcccall(1)

	.globl	_pf_wave, _pf_crow, _pf_cpack, _pf_cfar

	.area	_BANK30

PF_SX	= 0xBF04		; pathfind.c: окно волны (ширина, высота)
PF_SY	= 0xBF05
PF_Z	= 0xBF06		; этаж слепка

W	= 0xBF20		; pathfind.c W (pfw_t): поля по порядку
W_BX0	= W + 0			; окно этого захода
W_BY0	= W + 1
W_BX1	= W + 2
W_BY1	= W + 3
W_BUD	= W + 4			; бюджет времени
W_SZ	= W + 5			; этажей на карте
W_PART	= W + 6			; искать ближайшую к цели клетку
W_TX	= W + 7			; цель в окне
W_TY	= W + 8
W_PBD	= W + 9			; ближайшая к цели: расстояние, клетка
W_PBX	= W + 10
W_PBY	= W + 11
W_HEAD	= W + 12		; слово
W_TAIL	= W + 14		; слово
W_QX	= W + 16		; клетка для pf_cfar
W_QY	= W + 17
W_QZ	= W + 18
W_CX	= W + 19		; рабочие: текущая клетка
W_CY	= W + 20
W_CZ	= W + 21
W_CC	= W + 22		;   её цена
W_ST	= W + 23		;   на ступенях
W_D	= W + 24		;   направление
W_NX	= W + 25		;   соседняя клетка
W_NY	= W + 26
W_NZ	= W + 27
W_NB	= W + 28		;   её слепок
W_NC	= W + 29		;   цена прихода в неё
W_NI	= W + 30		;   слово: адрес её цены (#C000 + номер)
W_RP	= W + 32		; pf_crow: слово, части клеток ряда (c[0..3] клетки W_BX0)
W_RY	= W + 34		;   ряд
W_X	= W + 35		;   рабочие: клетка ряда,
W_EM	= W + 36		;   западная стена от соседа слева,
W_V	= W + 37		;   байт слепка,
W_BN	= W + 38		;   большие стены соседям (cpk; не W_NX: cpk зовёт и волна — клетки чужого этажа)

PC_WEST	= 1
PC_NORTH = 2
PC_STAIRS = 4
PC_NOFLOOR = 8
QBASE	= 0xF000		; очередь (PF_QUEUE)
QMAXH	= 4			; PF_QMAX = 1024 = #400: старший байт

;; void pf_wave(void): очередь W_HEAD..W_TAIL уже с началом; до опустения (или переполнения)
_pf_wave::
wv_loop:
	ld	hl, (W_HEAD)
	ld	de, (W_TAIL)
	or	a, a
	sbc	hl, de
	ret	z
	;; cur = queue[head++], head по кругу
	ld	hl, (W_HEAD)
	ld	b, h
	ld	c, l
	inc	hl
	ld	a, h
	cp	a, #QMAXH
	jr	c, 1$
	ld	hl, #0
1$:	ld	(W_HEAD), hl
	ld	h, b
	ld	l, c
	add	hl, hl
	ld	de, #QBASE
	add	hl, de
	ld	e, (hl)
	inc	hl
	ld	d, (hl)			; DE = cur
	;; cx = cur & 63, cy = cur >> 6
	ld	a, e
	and	a, #63
	ld	(W_CX), a
	ld	b, a
	ld	a, e
	rlca
	rlca
	and	a, #3
	ld	c, a
	ld	a, d
	add	a, a
	add	a, a
	or	a, c
	ld	(W_CY), a
	ld	c, a
	;; cc = цена, cz = откуда >> 3
	ld	a, d
	or	a, #0xC0
	ld	h, a
	ld	l, e
	ld	a, (hl)
	ld	(W_CC), a
	ld	a, h
	add	a, #0x10
	ld	h, a
	ld	a, (hl)
	rrca
	rrca
	rrca
	and	a, #0x1F
	ld	(W_CZ), a
	ld	d, a
	call	ci
	and	a, #PC_STAIRS
	ld	(W_ST), a
	xor	a, a
	ld	(W_D), a
wv_dir:
	;; nx, ny и окно захода (отрицательное — как беззнаковое больше любого края, bx1 < 64)
	ld	a, (W_D)
	ld	e, a
	ld	d, #0
	ld	hl, #wdx
	add	hl, de
	ld	a, (W_CX)
	add	a, (hl)
	ld	b, a
	ld	hl, #W_BX0
	cp	a, (hl)
	jp	c, wv_next
	ld	a, (W_BX1)
	cp	a, b
	jp	c, wv_next
	ld	hl, #wdy
	add	hl, de
	ld	a, (W_CY)
	add	a, (hl)
	ld	c, a
	ld	hl, #W_BY0
	cp	a, (hl)
	jp	c, wv_next
	ld	a, (W_BY1)
	cp	a, c
	jp	c, wv_next
	ld	a, b
	ld	(W_NX), a
	ld	a, c
	ld	(W_NY), a
	;; этаж после шага: вверх по ступеням, вниз, пока под ногами нет пола
	ld	a, (W_CZ)
	ld	d, a
	call	ci
	ld	(W_NB), a
	ld	a, (W_ST)
	or	a, a
	jr	z, 2$
	ld	a, d
	inc	a
	ld	hl, #W_SZ
	cp	a, (hl)
	jr	nc, 2$
	ld	d, a
	call	ci
	bit	3, a			; PC_NOFLOOR
	jr	nz, 3$
	ld	(W_NB), a
	jr	2$
3$:	dec	d
2$:	ld	a, d
	or	a, a
	jr	z, 4$
	ld	a, (W_NB)
	and	a, #PC_NOFLOOR
	jr	z, 4$
	dec	d
	call	ci
	ld	(W_NB), a
	jr	2$
4$:	ld	a, d
	ld	(W_NZ), a
	;; цена шага: 0 — не пройти (1, 2 — диагональная большая стена, тоже); наискось — в полтора раза
	ld	a, (W_NB)
	rrca
	rrca
	rrca
	rrca
	and	a, #0x0F
	cp	a, #3
	jp	c, wv_next
	ld	e, a
	ld	a, (W_D)
	rrca
	ld	a, e
	jr	nc, 5$
	srl	a
	add	a, e
5$:	ld	e, a
	;; nc = cc + цена: больше бюджета или не дешевле прежней — мимо
	ld	a, (W_CC)
	add	a, e
	jp	c, wv_next		; 256 и больше — бюджет (байт) всё равно меньше
	ld	e, a
	ld	a, (W_BUD)
	cp	a, e
	jp	c, wv_next
	ld	a, c			; адрес цены соседа: #C000 + ny * 64 + nx
	rrca
	rrca
	ld	h, a
	and	a, #0xC0
	or	a, b
	ld	l, a
	ld	a, h
	and	a, #0x0F
	or	a, #0xC0
	ld	h, a
	ld	a, e
	cp	a, (hl)
	jp	nc, wv_next
	ld	(W_NC), a
	ld	(W_NI), hl
	call	wall
	jp	nz, wv_next
	;; записать цену и откуда (направление, этаж в старших битах)
	ld	hl, (W_NI)
	ld	a, (W_NC)
	ld	(hl), a
	ld	a, h
	add	a, #0x10
	ld	h, a
	ld	a, (W_NZ)
	add	a, a
	add	a, a
	add	a, a
	ld	e, a
	ld	a, (W_D)
	or	a, e
	ld	(hl), a
	;; ближайшая к цели достижимая клетка (pf_partial_once)
	ld	a, (W_PART)
	or	a, a
	jr	z, 8$
	ld	a, (W_TX)
	ld	e, a
	ld	a, (W_NX)
	sub	a, e
	jr	nc, 6$
	neg
6$:	ld	e, a			; |nx - tx|
	ld	a, (W_TY)
	ld	d, a
	ld	a, (W_NY)
	sub	a, d
	jr	nc, 7$
	neg
7$:	cp	a, e
	jr	c, 9$
	jr	z, 9$
	ld	e, a			; ey > ex
9$:	ld	a, (W_PBD)
	cp	a, e
	jr	c, 8$
	jr	z, 8$
	ld	a, e
	ld	(W_PBD), a
	ld	a, (W_NX)
	ld	(W_PBX), a
	ld	a, (W_NY)
	ld	(W_PBY), a
8$:	;; в очередь: номер ny * 64 + nx
	ld	de, (W_NI)
	ld	a, d
	and	a, #0x0F
	ld	d, a
	ld	hl, (W_TAIL)
	ld	b, h
	ld	c, l
	add	hl, hl
	ld	a, h
	add	a, #>QBASE
	ld	h, a
	ld	(hl), e
	inc	hl
	ld	(hl), d
	inc	bc
	ld	a, b
	cp	a, #QMAXH
	jr	c, 10$
	ld	bc, #0
10$:	ld	(W_TAIL), bc
	ld	hl, (W_HEAD)
	or	a, a
	sbc	hl, bc
	jp	z, wv_loop		; очередь кончилась (хвост догнал голову): волна обрывается
wv_next:
	ld	a, (W_D)
	inc	a
	ld	(W_D), a
	cp	a, #8
	jp	c, wv_dir
	jp	wv_loop

;; Слепок клетки (B, C) окна на этаже D — A (pathfind.c cell_info): свой этаж — из слепка, чужой —
;; pf_cfar. BC и DE сохраняются
ci:
	ld	a, (PF_Z)
	cp	a, d
	jr	nz, ci_far
	ld	a, c
	rrca
	rrca
	ld	h, a
	and	a, #0xC0
	or	a, b
	ld	l, a
	ld	a, h
	and	a, #0x0F
	or	a, #0xE0
	ld	h, a
	ld	a, (hl)
	ret
ci_far:
	ld	a, b
	ld	(W_QX), a
	ld	a, c
	ld	(W_QY), a
	ld	a, d
	ld	(W_QZ), a
	push	bc
	push	de
	push	ix
	call	_pf_cfar
	pop	ix
	pop	de
	pop	bc
	ret

;; Стена на пути из текущей клетки по направлению W_D (pathfind.c wall_blocked): NZ — не пройти.
;; Проверки — тройки (dx, dy, слот) от текущей клетки; слот 1 — западная стена (PC_WEST = 1),
;; 2 — северная (PC_NORTH = 2): слот и есть бит слепка
wall:
	ld	a, (W_D)
	ld	e, a
	ld	d, #0
	ld	hl, #wofs
	add	hl, de
	ld	e, (hl)
	ld	hl, #wblk
	add	hl, de
	ld	b, #1
	rrca
	jr	nc, wl_loop
	ld	b, #4
wl_loop:
	push	bc
	ld	a, (W_CX)
	add	a, (hl)
	inc	hl
	ld	b, a
	ld	a, (W_CY)
	add	a, (hl)
	inc	hl
	ld	c, a
	ld	e, (hl)
	inc	hl
	push	hl
	ld	hl, #PF_SX
	ld	a, b
	cp	a, (hl)
	jr	nc, wl_blk
	inc	hl
	ld	a, c
	cp	a, (hl)
	jr	nc, wl_blk
	ld	a, (W_CZ)
	ld	d, a
	call	ci
	and	a, e
	jr	nz, wl_blk
	pop	hl
	pop	bc
	djnz	wl_loop
	;; наискось мимо диагональной большой стены (Pathfinding::isBlocked с O_BIGWALL и исключением
	;; BIGWALLNESW / NWSE): соседи по сторонам шага с ценой-меткой стены поперёк пути — не пройти
	ld	a, (W_D)
	rrca
	jr	nc, wl_free
	and	a, #3
	ld	e, a
	add	a, a
	add	a, a
	add	a, e
	ld	e, a
	ld	d, #0
	ld	hl, #wdg
	add	hl, de
	ld	e, (hl)		; метка стены, что не пускает (в старшей тетраде)
	inc	hl
	ld	b, #2
wd_loop:
	push	bc
	ld	a, (W_CX)
	add	a, (hl)
	inc	hl
	ld	b, a
	ld	a, (W_CY)
	add	a, (hl)
	inc	hl
	ld	c, a
	push	hl
	ld	a, (W_CZ)
	ld	d, a
	call	ci
	pop	hl
	pop	bc
	and	a, #0xF0
	cp	a, e
	jr	z, wd_blk
	djnz	wd_loop
wl_free:
	xor	a, a
	ret
wd_blk:
	ld	a, #1
	or	a, a
	ret
wl_blk:
	pop	hl
	pop	bc
	ld	a, #1
	or	a, a
	ret

;; void pf_crow(void): ряд W_RY слепка этажа (#E000), клетки W_BX0..W_BX1 — части клеток (по 4 байта)
;; с W_RP (pathfind.c cell_pack и bw_next, тот же результат): стены W и N частей, «большие стены»
;; объекта (свои — W и N, соседям — восточному в W_EM, южному в SMARK[x]), ступени, нет пола, цена
;; входа. Свойства частей — таблицы рабочей страницы по 256 байт (pathfind.h PF_TU, PF_TLEVEL,
;; PF_FLAGS, PF_BIGW)
TU_H	= 0xF8			; #C000 + PF_TU
TL_H	= 0xFB			; #C000 + PF_TLEVEL
FL_H	= 0xFC			; #C000 + PF_FLAGS
BW_H	= 0xFD			; #C000 + PF_BIGW
PF_STEP	= 0xBF07
SMARK	= 0xBF80		; pathfind.c pf_smark: северная стена от соседа сверху (большая стена), 64 байта
_pf_crow::
	ld	a, (W_BX0)
	ld	(W_X), a
	xor	a, a
	ld	(W_EM), a
	ld	hl, (W_RP)
cr_loop:
	push	hl
	call	cld
	call	cpk
	jp	cr_mark

;; B..E = части клетки c[0..3] с HL: пол, западная, северная, объект
cld:	ld	b, (hl)
	inc	hl
	ld	c, (hl)
	inc	hl
	ld	d, (hl)
	inc	hl
	ld	e, (hl)
	ret

;; uint8_t pf_cpack(const uint8_t *c): байт слепка клетки по её частям (pathfind.c cell_pack — клетки
;; чужого этажа)
_pf_cpack::
	call	cld
	call	cpk
	ld	a, (W_V)
	ret

;; Клетка B..E -> W_V (байт слепка без стен от соседей) и W_BN (большие стены соседям: бит 0 —
;; восточному, 1 — южному). Портит всё
cpk:	xor	a, a
	ld	(W_V), a
	ld	h, #TU_H		; стены, которые не пройти (TU 255)
	ld	a, c
	or	a, a
	jr	z, 1$
	ld	l, a
	ld	a, (hl)
	inc	a
	jr	nz, 1$
	ld	a, #PC_WEST
	ld	(W_V), a
1$:	ld	a, d
	or	a, a
	jr	z, 2$
	ld	l, a
	ld	a, (hl)
	inc	a
	jr	nz, 2$
	ld	a, (W_V)
	or	a, #PC_NORTH
	ld	(W_V), a
2$:	;; большая стена объекта w (1..9): своя (C) и соседям (D) — bw_own, bw_next
	ld	c, #0
	ld	d, #0
	ld	a, e
	or	a, a
	jr	z, 5$
	ld	l, a
	ld	h, #BW_H
	ld	a, (hl)
	or	a, a
	jr	z, 5$
	cp	a, #10
	jr	nc, 5$
	cp	a, #4
	jr	nc, 3$
	cp	a, #2
	jr	c, 20$			; 1 — блок
	call	dgok			; 2, 3 — диагональ: не пройти клетку (цена-метка, dg_set) — без стен
	jr	z, 5$
20$:	ld	c, #3			; 1..3: блок и диагонали — со всех сторон
	ld	d, #3
	jr	5$
3$:	cp	a, #9
	jr	nz, 4$
	ld	c, #3			; 9 WEST_AND_NORTH
	jr	5$
4$:	cp	a, #8
	jr	nz, 6$
	ld	d, #3			; 8 EAST_AND_SOUTH
	jr	5$
6$:	cp	a, #4
	jr	nz, 7$
	ld	c, #PC_WEST		; 4 WEST
	jr	5$
7$:	cp	a, #5
	jr	nz, 8$
	ld	c, #PC_NORTH		; 5 NORTH
	jr	5$
8$:	sub	a, #5			; 6 EAST — восточному (1), 7 SOUTH — южному (2)
	ld	d, a
5$:	ld	a, (W_V)
	or	a, c
	ld	(W_V), a
	ld	a, d
	ld	(W_BN), a
	;; ступени: T_Level пола или объекта <= -16 (меньший из двух)
	ld	h, #TL_H
	ld	a, b
	or	a, a
	jr	z, 9$
	ld	l, a
	ld	a, (hl)
	xor	a, #0x80
	cp	a, #0x71
	jr	c, 10$
9$:	ld	a, e
	or	a, a
	jr	z, 11$
	ld	l, a
	ld	a, (hl)
	xor	a, #0x80
	cp	a, #0x71
	jr	nc, 11$
10$:	ld	a, (W_V)
	or	a, #PC_STAIRS
	ld	(W_V), a
11$:	;; нет пола (части нет или MCD.No_Floor) — цена 0
	ld	a, b
	or	a, a
	jr	z, 12$
	ld	l, a
	ld	h, #FL_H
	bit	0, (hl)
	jr	z, 13$
12$:	ld	a, (W_V)
	or	a, #PC_NOFLOOR
	ld	(W_V), a
	ret
13$:	;; цена входа: пол плюс объект (байтом), меньше шага — шаг, без цены и объекта — шаг, до 15
	ld	h, #TU_H
	ld	l, b
	ld	a, (hl)
	inc	a
	ret	z			; пол не пройти
	dec	a
	ld	c, a
	ld	a, e
	or	a, a
	jr	z, 14$
	ld	l, a
	ld	a, (hl)
	inc	a
	jr	z, dg_set		; объект не пройти
	dec	a
	add	a, c
	ld	c, a
14$:	ld	a, (PF_STEP)
	ld	d, a
	ld	a, c
	or	a, a
	jr	z, 15$
	cp	a, d
	jr	nc, 16$
	ld	c, d
	jr	16$
15$:	ld	a, e
	or	a, a
	ret	nz
	ld	c, d
16$:	ld	a, c
	cp	a, #16
	jr	c, 17$
	ld	a, #15
17$:	add	a, a
	add	a, a
	add	a, a
	add	a, a
	ld	hl, #W_V
	or	a, (hl)
	ld	(hl), a
	ret
;; Диагональная большая стена (2 NESW, 3 NWSE) в клетке, которую не пройти: цена-метка 1 / 2 вместо 0
;; (шаг стоит от 4 — настоящая цена такой не бывает), стен со сторон нет; волна (wall) не пускает
;; наискось мимо неё поперёк диагонали
dg_set:	ld	h, #BW_H
	ld	l, e
	ld	a, (hl)
	sub	a, #2
	cp	a, #2
	ret	nc
	inc	a
	add	a, a
	add	a, a
	add	a, a
	add	a, a
	ld	hl, #W_V
	or	a, (hl)
	ld	(hl), a
	ret
;; Z — клетка B..E дойдёт до dg_set: пол есть (часть, не No_Floor) и проходим, объект — не пройти.
;; B, E сохраняются
dgok:	ld	a, b
	or	a, a
	jr	z, dg_no
	ld	l, a
	ld	h, #FL_H
	bit	0, (hl)
	jr	nz, dg_no
	ld	h, #TU_H
	ld	a, (hl)
	inc	a
	jr	z, dg_no
	ld	l, e
	ld	a, (hl)
	inc	a
	ret
dg_no:	or	a, #1
	ret
cr_mark:
	;; стены от соседей: слева (W_EM) — западная, сверху (SMARK[x]) — северная
	ld	a, (W_EM)
	or	a, a
	jr	z, 18$
	ld	a, (W_V)
	or	a, #PC_WEST
	ld	(W_V), a
18$:	ld	a, (W_X)
	and	a, #63
	add	a, #<SMARK
	ld	l, a
	ld	h, #>SMARK
	ld	a, (hl)
	or	a, a
	jr	z, 19$
	ld	a, (W_V)
	or	a, #PC_NORTH
	ld	(W_V), a
19$:	ld	a, (W_BN)
	ld	c, a
	and	a, #2
	ld	(hl), a
	ld	a, c
	and	a, #1
	ld	(W_EM), a
	;; в слепок: #E000 + y * 64 + x
	ld	a, (W_RY)
	rrca
	rrca
	ld	h, a
	and	a, #0xC0
	ld	c, a
	ld	a, (W_X)
	or	a, c
	ld	l, a
	ld	a, h
	and	a, #0x0F
	or	a, #0xE0
	ld	h, a
	ld	a, (W_V)
	ld	(hl), a
	pop	hl
	ld	de, #4
	add	hl, de
	ld	a, (W_X)
	ld	c, a
	inc	a
	ld	(W_X), a
	ld	a, (W_BX1)
	cp	a, c
	jp	nz, cr_loop
	ret

;; Направления 0..7 (pathfind.c pf_dx, pf_dy)
wdx:	.db	0, 1, 1, 1, 0, -1, -1, -1
wdy:	.db	-1, -1, 0, 1, 1, 1, 0, -1
;; Стены по направлениям (pathfind.c blk, blk_ofs): начало троек направления — в байтах
wofs:	.db	0, 3, 15, 18, 30, 33, 45, 48
; Наискось мимо диагональной стены: метка, что не пускает (1 NESW, 2 NWSE — старшая тетрада), и два
; соседа по сторонам шага — направления 1, 3, 5, 7
wdg:	.db	0x20, 1, 0, 0, -1
	.db	0x10, 1, 0, 0, 1
	.db	0x20, 0, 1, -1, 0
	.db	0x10, 0, -1, -1, 0
wblk:	.db	0, 0, 2
	.db	0, 0, 2,   1, -1, 1,   1, 0, 1,   1, 0, 2
	.db	1, 0, 1
	.db	1, 0, 1,   0, 1, 2,    1, 1, 2,   1, 1, 1
	.db	0, 1, 2
	.db	0, 0, 1,   0, 1, 1,    0, 1, 2,   -1, 1, 2
	.db	0, 0, 1
	.db	0, 0, 1,   0, 0, 2,    -1, 0, 2,  0, -1, 1
