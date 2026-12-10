;; Проигрыватель звуковых эффектов (11_sound.md «Эффекты»): кадр эффектов из кадрового прерывания,
;; сразу после кадра музыки (crt0.s). Звуки — потоки регистров AY по 3 байта на кадр в странице
;; пакета SFX.PAK (вшит в SPG, OxzConv/Core/SoundFx.cs); запускает их главный цикл (src/kernel/sfx.c:
;; канал, адрес кадров в Win3 и число кадров). Страницу эффектов прерывание ставит в Win3 через
;; фактическую теневую win3_real (как спрайт курсора, input.s cur_spr) и возвращает прежнюю.
;;
; Звук — до трёх голосов, каждый — свой канал со своим потоком (sfx.c); поток может идти через
;; границу страниц пакета (sx_rd).
;; Кадр: b0 = громкость (0-3) | тон (4) | шум (5) | биты 8-9 периода тона (6-7); b1 = биты 0-7 тона;
;; b2 = период шума (0-4) | биты 10-11 тона (5-6).
;; Чип и каналы выбирает sfx.c по режиму звука: байт выбора чипа _sfx_sel; _sfx_shared = 1 — AY общий
;; с музыкой, у неё забирается только канал C, а микшер (регистр 7) берётся с чипа и меняются лишь
;; биты канала C.
	.module sfx_s
	.globl	sfx_isr
	.globl	_sfx_ch
	.globl	_sfx_act
	.globl	_sfx_page
	.globl	_sfx_sel
	.globl	_sfx_shared
	.globl	win3_real

PAGE3_PORT	= 0x13AF

	.area	_CODE

;; Портит AF, BC, DE, HL (в isr_frame они сохранены)
sfx_isr::
	ld	a, (_sfx_act)
	or	a
	ret	z
	ld	a, (win3_real)
	ld	(sfx_w3), a
	ld	a, (_sfx_sel)
	ld	bc, #0xFFFD
	out	(c), a
	ld	a, (_sfx_shared)
	or	a
	ld	a, #0x3F		; микшер: все тоны и шумы выключены
	jr	z, 1$
	ld	a, #7			; общий с музыкой: её микшер, канал C — выключен
	out	(c), a
	in	a, (c)
	or	a, #0x24
1$:	ld	(sfx_mix), a
	ld	hl, #_sfx_ch
	xor	a, a
sx_loop:
	ld	(sfx_k), a
	push	hl
	inc	a			; маска канала 1 << k: add k раз
	ld	b, a
	ld	a, #1
	jr	3$
2$:	add	a, a
3$:	djnz	2$
	ld	(sfx_m), a
	ld	b, a
	ld	a, (_sfx_act)
	and	a, b
	jp	z, sx_next
	ld	e, (hl)			; адрес кадров, сколько осталось, страница канала
	inc	hl
	ld	d, (hl)
	inc	hl
	ld	a, (hl)
	or	a
	jp	z, sx_stop
	dec	(hl)
	inc	hl
	ld	a, (hl)
	ld	(sfx_pg), a
	ld	(win3_real), a		; раньше порта: прерывание курсора вернёт уже эту
	ld	bc, #PAGE3_PORT
	out	(c), a
	call	sx_rd
	ld	(sfx_b0), a
	call	sx_rd
	ld	(sfx_b1), a
	call	sx_rd
	ld	(sfx_b2), a
	ld	a, (sfx_pg)		; страница — могла смениться на стыке
	ld	(hl), a
	dec	hl
	dec	hl
	ld	(hl), d
	dec	hl
	ld	(hl), e
	ld	a, (sfx_k)		; тон: регистры 2k, 2k + 1
	add	a, a
	ld	d, a
	ld	a, (sfx_b1)
	call	ayw
	inc	d
	ld	a, (sfx_b2)		; биты 10-11 (5-6) -> 2-3
	rrca
	rrca
	rrca
	and	a, #0x0C
	ld	e, a
	ld	a, (sfx_b0)		; биты 8-9 (6-7) -> 0-1
	rlca
	rlca
	and	a, #0x03
	or	a, e
	call	ayw
	ld	a, (sfx_k)		; громкость: регистр 8 + k
	add	a, #8
	ld	d, a
	ld	a, (sfx_b0)
	and	a, #0x0F
	call	ayw
	ld	a, (sfx_b0)
	and	a, #0x20
	jr	z, 4$
	ld	d, #6			; период шума (общий для каналов)
	ld	a, (sfx_b2)
	and	a, #0x1F
	call	ayw
	ld	a, (sfx_m)		; шум включён: бит 3 + k микшера в 0
	rlca
	rlca
	rlca
	cpl
	ld	b, a
	ld	a, (sfx_mix)
	and	a, b
	ld	(sfx_mix), a
4$:	ld	a, (sfx_b0)
	and	a, #0x10
	jr	z, sx_next
	ld	a, (sfx_m)		; тон включён: бит k микшера в 0
	cpl
	ld	b, a
	ld	a, (sfx_mix)
	and	a, b
	ld	(sfx_mix), a
	jr	sx_next
sx_stop:				; эффект кончился: канал молчит и свободен
	ld	a, (sfx_m)
	cpl
	ld	b, a
	ld	a, (_sfx_act)
	and	a, b
	ld	(_sfx_act), a
	ld	a, (sfx_k)
	add	a, #8
	ld	d, a
	xor	a, a
	call	ayw
sx_next:
	pop	hl
	inc	hl
	inc	hl
	inc	hl
	inc	hl
	ld	a, (sfx_k)
	inc	a
	cp	a, #3
	jp	c, sx_loop
	ld	d, #7
	ld	a, (sfx_mix)
	call	ayw
	ld	a, (sfx_w3)
	ld	(win3_real), a
	ld	bc, #PAGE3_PORT
	out	(c), a
	ret

;; Байт потока кадров канала: A = (DE), DE + 1; на стыке #FFFF -> #0000 — следующая страница с #C000
;; (звук идёт через границу страниц пакета). Портит BC
sx_rd:
	ld	a, (de)
	inc	de
	push	af
	ld	a, d
	or	a, a
	jr	nz, 1$
	ld	d, #0xC0
	ld	a, (sfx_pg)
	inc	a
	ld	(sfx_pg), a
	ld	(win3_real), a
	ld	bc, #PAGE3_PORT
	out	(c), a
1$:	pop	af
	ret

;; Регистр D чипа (выбран байтом _sfx_sel) = A. Портит BC
ayw:
	ld	bc, #0xFFFD
	out	(c), d
	ld	b, #0xBF
	out	(c), a
	ret

	.area	_MUSIC			; после переменных музыки (music_s.s): пишут только ядро и банк 12
_sfx_ch::	.ds	12		; каналы 0-2: адрес кадров в Win3 (2), осталось кадров (1), страница (1)
_sfx_act::	.ds	1		; биты каналов, которые играют
_sfx_page::	.ds	1		; первая страница эффектов (пакет SFX.PAK; 0 — нет)
_sfx_sel::	.ds	1		; байт выбора чипа (#FFFD)
_sfx_shared::	.ds	1		; 1 — AY общий с музыкой (только канал C)
sfx_w3:		.ds	1
sfx_mix:	.ds	1
sfx_k:		.ds	1
sfx_m:		.ds	1
sfx_b0:		.ds	1
sfx_b1:		.ds	1
sfx_b2:		.ds	1
sfx_pg:		.ds	1		; страница канала, который читается
