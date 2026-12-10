;; Банк 28: команды дисплей-листа боя (scr_battle.c, 17 §2) — кадр карты или бойца в 8 байт
;; регистров DMA (BLT1 | D_ALGN | ASZ): источник подряд (строка — ширина кадра), приёмник — кольцо
;; 512 x 512 холста карты (17 §3, раскладка Б): мировая точка (x, y) лежит в столбце
;; (x + BIAS) & 511 и строке (y + BIAS) & 511; страница строки r — холст + (r >> 5) (холст
;; добавляет dl_run), смещение — (r & 31) << 9. Запись кадра (tile_tab, unit_tab, TE_SIZE = 8):
;; [0] страница, [1..2] смещение, [3] DMALEN, [4] высота, [5] dx, [6] dy, [7] ширина. Был C:
;; на ассемблере вчетверо короче — банк 28 не вмещал ходьбу бойцов — и быстрее (обвязка на C —
;; узкое место рендера, 17 §0).
;;
;; dl_blit — кадр целиком; dl_blit_clip — кадр в прямоугольнике (маски Map::drawUnit для
;; идущего бойца). Кадр не на стыке кольца — одна команда, иначе команда на строку (на стыке по
;; X — две: конец строки и начало; на стыке по Y строки продолжаются с нулевой).

	.module scr_battle_s
	.optsdcc -mz80 sdcccall(1)

	.globl	_dl_blit, _dl_blit_clip, _dl_run, _ring_fill, _ring_copy, _pg_map3
	.globl	_rb_x
	.globl	_rb_y
	.globl	_dl_n, _dl_page, _dl_over, _tgt_d, _vis_pg
	.globl	___sdcc_bcall_ehl, _sh_get, b_sh_get

DR	= 0xB300			; рабочие переменные — начало памяти банка (build.ps1 ram), до tile_tab
DR_E	= DR + 0			; запись кадра
DR_BX	= DR + 2			; столбец кольца первой точки (0..511, чётный)
DR_BY	= DR + 4			; строка кольца первой строки (0..511)
DR_C0	= DR + 6			; первый столбец кадра
DR_W	= DR + 7			; ширина (чётная)
DR_R0	= DR + 8			; первая строка кадра
DR_N	= DR + 9			; строк
DR_W1	= DR + 10			; ширина до конца строки кольца
DR_W2	= DR + 11			;   и остаток с её начала
DR_SO	= DR + 12			; источник: смещение
DR_SP	= DR + 14			;   и страница
DR_STEP	= DR + 15			; шаг строки источника (ширина кадра)
CL_X	= DR + 16			; dl_blit_clip: аргументы (int16)
CL_Y	= DR + 18
CL_CX0	= DR + 20
CL_CX1	= DR + 22
CL_CY0	= DR + 24
CL_CY1	= DR + 26
CL_FX	= DR + 28			;   левый верхний угол кадра
CL_FY	= DR + 30
CL_TOP	= DR + 32			;   первая строка (мировая)
CL_LEFT	= DR + 34			;   первый столбец (мировой)
DR_TD	= DR + 36			; dl_run: первая страница целевого холста
DR_PG	= DR + 37			; emit: страница строки в холсте (0..15)
RO_CP	= DR + 38			; ring_*: 1 — копия, 0 — гашение
RO_C0	= DR + 39			;   столбец куска
RO_NX	= DR + 41			;   столбцов осталось
RO_R00	= DR + 43			;   первая строка
RO_NY0	= DR + 45			;   строк всего
RO_W	= DR + 47			;   ширина куска
RO_R0	= DR + 49			;   строка куска
RO_NY	= DR + 51			;   строк осталось
RO_H	= DR + 53			;   высота куска
RO_SD	= DR + 55			;   холсты: источник и приёмник
RO_DD	= DR + 56
RO_O	= DR + 57			;   смещение куска в странице
SH_V	= 0xB3E9			; bview.c dl_sh: тень клетки для блитов (0 — без тени)
SH_REC	= 0xB3EA			; запись кадра с источником из кэша затенённых (8 байт)
BIAS	= 1024				; мировые X и Y — в ±1024: сдвиг делает их положительными
CANVAS_X = 0x30				; map.h CANVAS2_PAGE ^ CANVAS3_PAGE: видимый ^ CANVAS_X — скрытый
DMA_RUN	= 0x99				; DMA_BLT1 | DMA_D_ALGN | DMA_ASZ (tsconf.h)
DMA_CPY	= 0x39				; DMA_RAM_RAM | DMA_S_ALGN | DMA_D_ALGN | DMA_ASZ
DMA_FIL	= 0x1C				; DMA_FILL | DMA_D_ALGN | DMA_ASZ

	.area	_BANK28

;; void dl_run(void) — прогон списка в холст _tgt_d (в списке страница — номер в холсте 0..15):
;; на команду — ожидание DMA (DMAStatus, бит 7) и восемь регистров, порты #1A..#1F подряд.
;; Список — две страницы подряд: на 2048-й команде адрес переходит через #FFFF.
_dl_run::
	ld	a, (_tgt_d)
	ld	(DR_TD), a
	ld	a, (_dl_page)
	call	_pg_map3			; A — прежняя страница Win3
	push	af
	ld	de, (_dl_n)
	ld	hl, #0xC000
1$:	ld	a, d
	or	a, e
	jr	z, 9$
	ld	bc, #0x27AF
2$:	in	a, (c)
	add	a, a
	jr	c, 2$				; DMA ещё работает
	ld	b, #0x1A
	ld	a, (hl)				; SAL, SAH, SAX, DAL, DAH
	out	(c), a
	inc	hl
	inc	b
	ld	a, (hl)
	out	(c), a
	inc	hl
	inc	b
	ld	a, (hl)
	out	(c), a
	inc	hl
	inc	b
	ld	a, (hl)
	out	(c), a
	inc	hl
	inc	b
	ld	a, (hl)
	out	(c), a
	inc	hl
	inc	b
	ld	a, (DR_TD)			; DAX — в целевом холсте
	add	a, (hl)
	out	(c), a
	inc	hl
	ld	b, #0x26			; DMALEN
	ld	a, (hl)
	out	(c), a
	inc	hl
	ld	b, #0x28			; DMANUM
	ld	a, (hl)
	out	(c), a
	inc	hl
	ld	b, #0x27			; DMACTRL — запуск
	ld	a, #DMA_RUN
	out	(c), a
	dec	de
	ld	a, h
	or	a, l
	jr	nz, 1$
	push	de				; вторая страница списка
	ld	a, (_dl_page)
	inc	a
	call	_pg_map3
	pop	de
	ld	hl, #0xC000
	jr	1$
9$:	pop	af
	jp	_pg_map3

;; Место под команду: HL — адрес в подключённой странице списка; H = 0 — список полон
;; (dl_over++). На 2048-й записи подключается вторая страница (DL_PAGE_N). Портит A, DE.
dl_put:
	ld	hl, (_dl_n)
	ld	a, h
	cp	a, #0x10			; DL_MAX = 4096
	jr	nc, 2$
	cp	a, #0x08			; DL_PAGE_N = #0800 — перевалили во вторую страницу
	jr	nz, 1$
	ld	a, l
	or	a, a
	jr	nz, 1$
	push	hl
	ld	a, (_dl_page)
	inc	a
	call	_pg_map3
	pop	hl
1$:	ld	e, l
	ld	d, h
	inc	de
	ld	(_dl_n), de
	ld	a, h
	and	a, #0x07
	ld	h, a
	add	hl, hl
	add	hl, hl
	add	hl, hl
	ld	a, h
	or	a, #0xC0			; #C000 + (n & #7FF) * 8
	ld	h, a
	ret
2$:	ld	hl, (_dl_over)
	inc	hl
	ld	(_dl_over), hl
	ld	hl, #0
	ret

;; Команда: источник DR_SO / DR_SP, приёмник — строка кольца DR_BY, столбец BC; DMALEN = D,
;; DMANUM = E
emit:
	push	de
	push	bc
	call	dl_put
	pop	bc
	pop	de
	ld	a, h
	or	a, a
	ret	z				; список полон
	ld	a, (DR_SO)
	ld	(hl), a
	inc	hl
	ld	a, (DR_SO + 1)
	ld	(hl), a
	inc	hl
	ld	a, (DR_SP)
	ld	(hl), a
	inc	hl
	push	de
	push	hl
	ld	hl, (DR_BY)			; строка кольца r (0..511)
	ld	a, h
	add	a, a
	add	a, a
	add	a, a
	ld	d, a
	ld	a, l
	rlca
	rlca
	rlca
	and	a, #0x07
	or	a, d
	ld	(DR_PG), a			; страница в холсте — r >> 5
	ld	a, l
	and	a, #0x1F
	add	a, a
	ld	h, a
	ld	l, #0				; смещение строки — (r & 31) << 9
	add	hl, bc				; + столбец
	ex	de, hl
	pop	hl
	ld	(hl), e
	inc	hl
	ld	(hl), d
	inc	hl
	ld	a, (DR_PG)
	ld	(hl), a
	inc	hl
	pop	de
	ld	(hl), d
	inc	hl
	ld	(hl), e
	ret

;; HL — смещение источника: дошло до #4000 — следующая страница
norm:
	bit	6, h
	ret	z
	res	6, h
	push	hl
	ld	hl, #DR_SP
	inc	(hl)
	pop	hl
	ret

;; Строки кадра: DR_N строк с DR_R0, столбцы DR_C0 .. +DR_W; первая точка — (DR_BX, DR_BY)
rows:
	ld	hl, (DR_E)
	ld	a, (hl)
	ld	(DR_SP), a
	inc	hl
	ld	e, (hl)
	inc	hl
	ld	d, (hl)				; DE = смещение источника кадра
	ld	bc, #5
	add	hl, bc
	ld	a, (hl)
	ld	(DR_STEP), a
	ld	c, a
	ld	b, #0
	ex	de, hl				; HL = смещение, BC = шаг
	ld	a, (DR_R0)
	or	a, a
	jr	z, 2$
1$:	add	hl, bc				; + r0 строк (r0 < 40)
	dec	a
	jr	nz, 1$
2$:	ld	a, (DR_C0)
	ld	e, a
	ld	d, #0
	add	hl, de				; + c0 столбцов
	call	norm
	ld	(DR_SO), hl
	ld	hl, #512			; до конца строки кольца: 512 - bx
	ld	de, (DR_BX)
	or	a, a
	sbc	hl, de
	ld	a, (DR_W)
	ld	e, a
	ld	d, #0
	push	hl
	or	a, a
	sbc	hl, de
	pop	hl
	jr	c, 3$				; не влезает — w1 = 512 - bx (меньше w)
	ld	l, e				; влезает целиком
3$:	ld	a, l
	ld	(DR_W1), a
	ld	b, a
	ld	a, (DR_W)
	sub	a, b
	ld	(DR_W2), a
	jr	nz, 4$
	ld	a, (DR_STEP)			; полные строки без стыков — одной командой
	ld	b, a
	ld	a, (DR_W)
	cp	a, b
	jr	nz, 4$
	ld	hl, (DR_BY)			;   и не через низ кольца: by + n <= 512
	ld	a, (DR_N)
	ld	e, a
	ld	d, #0
	add	hl, de
	ld	a, h
	cp	a, #2
	jr	c, 8$
	jr	nz, 4$
	ld	a, l
	or	a, a
	jr	nz, 4$
8$:	ld	hl, (DR_E)
	inc	hl
	inc	hl
	inc	hl
	ld	d, (hl)				; DMALEN кадра
	ld	a, (DR_N)
	dec	a
	ld	e, a
	ld	bc, (DR_BX)
	jp	emit
4$:	ld	a, (DR_N)
	or	a, a
	ret	z
5$:	push	af
	ld	a, (DR_W1)
	or	a, a
	jr	z, 6$
	srl	a
	dec	a
	ld	d, a
	ld	e, #0
	ld	bc, (DR_BX)
	call	emit
6$:	ld	a, (DR_W2)
	or	a, a
	jr	z, 7$
	ld	hl, (DR_SO)			; остаток строки — с начала строки кольца
	push	hl
	ld	a, (DR_SP)
	push	af
	ld	a, (DR_W1)
	ld	e, a
	ld	d, #0
	add	hl, de
	call	norm
	ld	(DR_SO), hl
	ld	a, (DR_W2)
	srl	a
	dec	a
	ld	d, a
	ld	e, #0
	ld	bc, #0
	call	emit
	pop	af
	ld	(DR_SP), a
	pop	hl
	ld	(DR_SO), hl
7$:	ld	hl, (DR_SO)			; следующая строка
	ld	a, (DR_STEP)
	ld	e, a
	ld	d, #0
	add	hl, de
	call	norm
	ld	(DR_SO), hl
	ld	hl, (DR_BY)			; строка кольца + 1 (за 511 — нулевая)
	inc	hl
	ld	a, h
	and	a, #1
	ld	h, a
	ld	(DR_BY), hl
	pop	af
	dec	a
	jr	nz, 5$
	ret

;; HL = (HL + начало кольца) & 511 — столбец (ringx: _rb_x) или строка (ringy: _rb_y) кольца мировой
;; координаты; начало выбирает полная сборка вида (bview.c draw_map): шов кольца — за краями окна
ringx:
	ld	bc, (_rb_x)
	jr	ring1
ringy:
	ld	bc, (_rb_y)
ring1:
	add	hl, bc
	ld	a, h
	and	a, #1
	ld	h, a
	ret

;; Тень (25 §4.2, Map.cpp:645-771): у клетки с тенью SH_V кадр HL подменяется копией SH_REC, источник
;; которой — затенённая копия кадра в кэше (банк 41 sh_get, Surface::blitNShade); нет места — кадр
;; как есть. Кадры курсора (cur_tab, #B3xx) — без тени (blitNShade(.., 0), Map.cpp:699).
;; DE, IX, IY сохраняются.
shade:
	ld	a, (SH_V)
	or	a, a
	ret	z
	ld	c, a
	ld	a, h
	cp	a, #0xB3
	ret	z
	push	de
	push	ix
	push	iy
	push	hl
	ld	b, (hl)				; страница
	inc	hl
	ld	e, (hl)
	inc	hl
	ld	d, (hl)
	push	de
	pop	ix				; смещение
	inc	hl
	ld	e, (hl)				; DMALEN
	inc	hl
	ld	d, (hl)				; строк
	push	de
	pop	iy
	ld	d, c
	ld	e, #b_sh_get
	ld	hl, #_sh_get
	call	___sdcc_bcall_ehl		; A — страница копии, HL — смещение
	pop	de				; запись кадра
	or	a, a
	jr	z, 1$
	ex	de, hl
	push	hl
	ld	hl, #SH_REC
	ld	(hl), a
	inc	hl
	ld	(hl), e
	inc	hl
	ld	(hl), d
	inc	hl
	ex	de, hl				; DE — SH_REC + 3
	pop	hl
	inc	hl
	inc	hl
	inc	hl
	ld	bc, #5				; DMALEN, строк, dx, dy, ширина
	ldir
	ld	hl, #SH_REC
	jr	2$
1$:	ex	de, hl
2$:	pop	iy
	pop	ix
	pop	de
	ret

;; void dl_blit(const uint8_t *e /*HL*/, int16_t x /*DE*/, int16_t y /*стек*/) — мировая точка
;; угла клетки (x, y)
_dl_blit::
	call	shade
	pop	bc
	pop	iy				; y
	push	bc
	ld	(DR_E), hl
	ld	bc, #7
	add	hl, bc
	ld	a, (hl)				; ширина
	or	a, a
	ret	z				; пустой кадр
	ld	(DR_W), a
	dec	hl
	dec	hl
	ld	c, (hl)				; dx
	ld	b, #0
	ex	de, hl				; HL = x, DE = &e[5]
	add	hl, bc
	call	ringx
	bit	0, l
	ret	nz				; нечётный столбец — DMA адресует словами
	ld	(DR_BX), hl
	ex	de, hl
	inc	hl
	ld	c, (hl)				; dy
	ld	b, #0
	push	iy
	pop	hl
	add	hl, bc				; y + dy
	call	ringy
	ld	(DR_BY), hl
	ld	de, (DR_E)
	inc	de
	inc	de
	inc	de
	inc	de
	ld	a, (de)
	ld	(DR_N), a			; строк = высота кадра
	ld	e, a
	ld	d, #0
	add	hl, de				; не через низ кольца: by + h <= 512
	ld	a, h
	cp	a, #2
	jr	c, 3$
	jr	nz, 4$
	ld	a, l
	or	a, a
	jr	nz, 4$
3$:	ld	hl, (DR_BX)			; и не через правый край: bx + w <= 512
	ld	a, (DR_W)
	ld	e, a
	ld	d, #0
	add	hl, de
	ld	a, h
	cp	a, #2
	jr	c, 5$
	jr	nz, 4$
	ld	a, l
	or	a, a
	jr	nz, 4$
5$:	ld	hl, (DR_E)			; быстрый путь: кадр целиком — одна команда
	ld	a, (hl)
	ld	(DR_SP), a
	inc	hl
	ld	a, (hl)
	ld	(DR_SO), a
	inc	hl
	ld	a, (hl)
	ld	(DR_SO + 1), a
	inc	hl
	ld	d, (hl)				; DMALEN
	ld	a, (DR_N)
	dec	a
	ld	e, a				; строк - 1
	ld	bc, (DR_BX)
	jp	emit
4$:	xor	a, a				; на стыке кольца — по строкам
	ld	(DR_R0), a
	ld	(DR_C0), a
	jp	rows

;; HL = max(HL, DE) со знаком (DE не меняется)
smax:
	call	scmp
	ret	nc
	ex	de, hl
	ret

;; HL = min(HL, DE) со знаком
smin:
	call	scmp
	ret	c
	ex	de, hl
	ret

;; Сравнение со знаком: перенос — HL < DE. HL и DE не меняются
scmp:
	push	hl
	push	de
	ld	a, h
	xor	a, #0x80
	ld	h, a
	ld	a, d
	xor	a, #0x80
	ld	d, a
	or	a, a
	sbc	hl, de
	pop	de
	pop	hl
	ret

;; void dl_blit_clip(const uint8_t *e /*HL*/, int16_t x /*DE*/, int16_t y, int16_t cx0, int16_t cx1,
;;                   int16_t cy0, int16_t cy1 /*стек*/) — кадр, обрезанный прямоугольником
;; [cx0, cx1) x [cy0, cy1) (мировые; края по X чётные)
_dl_blit_clip::
	call	shade
	pop	iy				; адрес возврата
	ld	(DR_E), hl
	ld	(CL_X), de
	pop	hl
	ld	(CL_Y), hl
	pop	hl
	ld	(CL_CX0), hl
	pop	hl
	ld	(CL_CX1), hl
	pop	hl
	ld	(CL_CY0), hl
	pop	hl
	ld	(CL_CY1), hl
	push	iy
	ld	hl, (DR_E)
	ld	bc, #4
	add	hl, bc
	ld	a, (hl)				; высота
	ld	(DR_N), a
	inc	hl
	ld	e, (hl)				; dx
	inc	hl
	ld	c, (hl)				; dy
	inc	hl
	ld	a, (hl)				; ширина
	or	a, a
	ret	z
	ld	(DR_STEP), a
	ld	d, #0
	ld	hl, (CL_X)
	add	hl, de
	ld	(CL_FX), hl			; fx = x + dx
	ld	hl, (CL_Y)
	ld	b, #0
	add	hl, bc
	ld	(CL_FY), hl			; fy = y + dy
	; строки: top = max(cy0, fy), bot = min(cy1, fy + h)
	ld	de, (CL_CY0)
	call	smax
	ld	(CL_TOP), hl
	ld	hl, (CL_FY)
	ld	a, (DR_N)
	ld	e, a
	ld	d, #0
	add	hl, de
	ld	de, (CL_CY1)
	call	smin				; HL = bot
	ld	de, (CL_TOP)
	call	scmp
	ret	c				; bot < top
	or	a, a
	sbc	hl, de
	ret	z				; bot = top
	ld	a, l
	ld	(DR_N), a			; строк
	ex	de, hl				; HL = top
	push	hl
	call	ringy
	ld	(DR_BY), hl			; первая строка кольца
	pop	hl
	ld	de, (CL_FY)
	or	a, a
	sbc	hl, de
	ld	a, l
	ld	(DR_R0), a			; r0 = top - fy
	; столбцы: left = max(cx0, fx), right = min(cx1, fx + w)
	ld	hl, (CL_FX)
	ld	de, (CL_CX0)
	call	smax
	ld	(CL_LEFT), hl
	ld	hl, (CL_FX)
	ld	a, (DR_STEP)
	ld	e, a
	ld	d, #0
	add	hl, de
	ld	de, (CL_CX1)
	call	smin				; HL = right
	ld	de, (CL_LEFT)
	call	scmp
	ret	c
	or	a, a
	sbc	hl, de
	ret	z
	ld	a, l
	ld	(DR_W), a			; ширина
	ex	de, hl
	push	hl
	ld	de, (CL_FX)
	or	a, a
	sbc	hl, de
	ld	a, l
	ld	(DR_C0), a			; c0 = left - fx
	pop	hl
	call	ringx
	ld	(DR_BX), hl			; столбец кольца
	jp	rows

;; HL = min(HL, DE) без знака
umin:
	push	hl
	or	a, a
	sbc	hl, de
	pop	hl
	ret	c
	ex	de, hl
	ret

;; void ring_fill(int16_t lo /*HL*/, int16_t hi /*DE*/, int16_t top, int16_t bot /*стек*/) —
;; погасить прямоугольник кольца [lo, hi] x [top, bot] (мировые) в холсте _tgt_d: DMA FILL
;; повторяет слово источника — первое слово куска обнуляется, оно же источник (втрое дешевле
;; переноса). void ring_copy(...) — тот же прямоугольник из скрытого холста в видимый (2D DMA, у
;; обоих шаг строки 512). На стыках кольца — до четырёх кусков, за запуск — не больше 256 строк.
;; Был C (ring_op): на ассемблере вчетверо короче.
_ring_fill::
	xor	a, a
	jr	ro_go
_ring_copy::
	ld	a, #1
ro_go:
	ld	(RO_CP), a
	pop	iy				; адрес возврата
	push	hl				; lo
	ex	de, hl
	or	a, a
	sbc	hl, de
	inc	hl				; столбцов: hi - lo + 1, не больше кольца
	ld	de, #512
	call	umin
	ld	(RO_NX), hl
	pop	hl
	call	ringx
	ld	(RO_C0), hl
	pop	de				; top
	pop	hl				; bot
	push	iy
	push	de
	or	a, a
	sbc	hl, de
	inc	hl				; строк: bot - top + 1, не больше кольца
	ld	de, #512
	call	umin
	ld	(RO_NY0), hl
	pop	hl
	call	ringy
	ld	(RO_R00), hl
	ld	a, (_tgt_d)			; холсты: гашение — в целевом
	ld	b, a
	ld	c, a
	ld	a, (RO_CP)
	or	a, a
	jr	z, 1$
	ld	a, (_vis_pg)			; копия — из скрытого в видимый
	ld	c, a
	xor	a, #CANVAS_X
	ld	b, a
1$:	ld	a, b
	ld	(RO_SD), a
	ld	a, c
	ld	(RO_DD), a
2$:	ld	hl, (RO_NX)			; по столбцам: до конца строки кольца
	ld	a, h
	or	a, l
	ret	z
	ld	hl, #512
	ld	de, (RO_C0)
	or	a, a
	sbc	hl, de
	ld	de, (RO_NX)
	call	umin
	ld	(RO_W), hl
	ld	hl, (RO_R00)
	ld	(RO_R0), hl
	ld	hl, (RO_NY0)
	ld	(RO_NY), hl
3$:	ld	hl, (RO_NY)			; по строкам: до низа кольца, не больше 256
	ld	a, h
	or	a, l
	jp	z, 6$
	ld	hl, #512
	ld	de, (RO_R0)
	or	a, a
	sbc	hl, de
	ld	de, (RO_NY)
	call	umin
	ld	de, #256
	call	umin
	ld	(RO_H), hl
	ld	hl, (RO_R0)			; страница r0 >> 5, смещение ((r0 & 31) << 9) + c0
	ld	a, l
	and	a, #0x1F
	add	a, a
	ld	d, a
	ld	e, #0
	ld	a, h
	add	a, a
	add	a, a
	add	a, a
	ld	b, a
	ld	a, l
	rlca
	rlca
	rlca
	and	a, #0x07
	or	a, b
	ld	(DR_PG), a
	ld	hl, (RO_C0)
	add	hl, de
	ld	(RO_O), hl
	ld	a, (RO_CP)
	or	a, a
	jr	nz, 4$
	ld	a, (RO_DD)			; гашение: обнулить первое слово куска (через Win3)
	ld	hl, #DR_PG
	add	a, (hl)
	call	_pg_map3			; A — прежняя страница
	ld	hl, (RO_O)
	set	7, h
	set	6, h
	ld	(hl), #0
	inc	hl
	ld	(hl), #0
	call	_pg_map3
4$:	ld	bc, #0x27AF
5$:	in	a, (c)
	add	a, a
	jr	c, 5$				; DMA ещё работает
	ld	hl, (RO_O)
	ld	de, (DR_PG)			; E — страница в холсте
	ld	b, #0x1A
	out	(c), l				; SAL, SAH
	inc	b
	out	(c), h
	inc	b
	ld	a, (RO_SD)
	add	a, e
	out	(c), a				; SAX
	inc	b
	out	(c), l				; DAL, DAH
	inc	b
	out	(c), h
	inc	b
	ld	a, (RO_DD)
	add	a, e
	out	(c), a				; DAX
	ld	hl, (RO_W)
	inc	hl
	srl	h
	rr	l
	dec	l				; DMALEN = (w + 1) / 2 - 1
	ld	b, #0x26
	out	(c), l
	ld	a, (RO_H)
	dec	a				; DMANUM = h - 1
	ld	b, #0x28
	out	(c), a
	ld	a, (RO_CP)
	or	a, a
	ld	a, #DMA_FIL
	jr	z, 7$
	ld	a, #DMA_CPY
7$:	ld	b, #0x27
	out	(c), a
8$:	in	a, (c)
	add	a, a
	jr	c, 8$				; дождаться конца
	ld	hl, (RO_NY)
	ld	de, (RO_H)
	or	a, a
	sbc	hl, de
	ld	(RO_NY), hl
	ld	hl, (RO_R0)
	add	hl, de
	ld	a, h
	and	a, #1
	ld	h, a
	ld	(RO_R0), hl
	jp	3$
6$:	ld	hl, (RO_NX)			; следующий кусок — с начала строки кольца
	ld	de, (RO_W)
	or	a, a
	sbc	hl, de
	ld	(RO_NX), hl
	ld	hl, #0
	ld	(RO_C0), hl
	jp	2$
