;; Стартовый код и ядро OpenXComZX (sdasz80, SDCC 4.5, --sdcccall 1).
;;
;; Раскладка — src/inc/memmap.h, project_docs/08_ui_port_plan.md §4:
;;   Win0 #0000-#3FFF  стр. #04 ядро: RST, общий код (_CODE, _HOME...) с #0100,
;;                     стек вниз от #3E00, векторы IM2 #3EFB-#3F00
;;   Win1 #4000-#7FFF  стр. #05 данные: _DATA.._HEAP; заглушка входа #7FE0
;;   Win2 #8000-#BFFF  банки кода (__banked, set_bank/get_bank — bank.s)
;;   Win3 #C000-#FFFF  дальние данные (без кэша)
;;
;; Загрузчик SPG ставит Win1 = стр. 5, Win2 = стр. 2, в Win0 — ПЗУ, и прыгает
;; на заглушку #7FE0 (PC из заголовка) с запрещёнными прерываниями.
;; Этот файл линкуется первым: он задаёт порядок областей.

	.module crt0
	.globl	_boot
	.globl	b_boot
	.globl	___sdcc_bcall_ehl
	.globl	_pack_total
	.globl	_pack_count
	.globl	input_isr
	.globl	mus_isr
	.globl	sfx_isr
	.globl	_mus_state
	.globl	_frames
	.globl	_input_on
	.globl	_dma_palette
	.globl	win3_real

KERNEL_PAGE	= 0x04
IM2_I		= 0x3E
STACK_TOP	= 0x3EF0		; выше — векторы IM2 (#3EFB-#3F00), их трогать нельзя
;; Ниже этой границы под стеком остаётся кольцо музыки (#1E00-#2E0F): если стек дойдёт
;; туда, подкачка с карты и прерывание музыки затрут адреса возврата, и машина уедет в
;; никуда — видели это не раз (findings_log, 2026-09-26). Сторож в прерывании ловит
;; приближение и честно падает с сообщением, вместо тихой порчи памяти.
STACK_GUARD	= 0x31			; старший байт SP: ниже — авария. #3000-#300A — переменные
;; плеера (mus_rd, mus_out и прочее): затрёшь их — прерывание уйдёт по случайному адресу

;; ---------------------------------------------------------------------
;; Абсолютные адреса: RST, векторы IM2, заглушка входа
;; ---------------------------------------------------------------------
	.area	_HEADER (ABS)

	.org	0x0000
	;; RST 0 / переход по нулевому указателю — авария
	di
	jp	panic

	.org	0x0038
	;; RST 38 (IM1 не используется)
	ei
	reti

	;; Векторы IM2: I = #3E, на шине #FB (DMA), #FD (LINE), #FF (FRAME).
	.org	0x3EFB
	.dw	isr_nop		; #3EFB DMA (не включено: INTMask = только кадр; очередь dmaq убрана)
	.dw	isr_nop		; #3EFD LINE (в TSConf приходит на каждой строке — не используем)
	.dw	isr_frame	; #3EFF FRAME (байты #3EFF-#3F00)

	;; Заглушка входа SPG — в конце страницы данных (Win1, стр. #05):
	;; подключить ядро в Win0 и перейти в него. 17 байт: #7FE0-#7FF0.
	.org	0x7FE0
	di
	ld	bc, #0x10AF		; Page0 = страница ядра
	ld	a, #KERNEL_PAGE
	out	(c), a
	ld	b, #0x21		; MemConfig = W0_RAM | W0_MAP_N | W0_WE
	ld	a, #0x0E
	out	(c), a
	jp	_start

;; ---------------------------------------------------------------------
;; Порядок областей. Области без явной базы цепляются к предыдущей:
;;   _CODE (--code-loc #0100) … _GSFINAL — общий код в Win0,
;;   _DATA (--data-loc #4000) … _KDATA   — данные в Win1.
;; Банки BANKn получают базу через -Wl-bBANKn=0xn8000.
;; ---------------------------------------------------------------------
	.area	_CODE
	.area	_HOME
	.area	_INITIALIZER
	.area	_GSINIT
	.area	_GSFINAL
	.area	_DATA
	.area	_INITIALIZED
	.area	_BSEG
	.area	_BSS
	.area	_HEAP
	.area	_KDATA
	.area	_DMABUF			; база -Wl-b_DMABUF=0x7C00 (чётная), dmabuf.s
	.area	_MUSIC			; база -Wl-b_MUSIC=0x2800 (Win0), music_s.s

;; ---------------------------------------------------------------------
;; Ядро (общий код, Win0)
;; ---------------------------------------------------------------------
	.area	_CODE

_start::
	di
	ld	sp, #STACK_TOP

	;; Область стека заполняется меткой #A5: видно, докуда он проседал (peek в сценарии),
	;; и автотест проверяет, что до кольца музыки под ним стек не добрался (22 §10.9).
	;; В геоскейпе стек уходит примерно на 2 КБ — кольцо музыки раньше стояло у него на пути.
	ld	hl, #0x3010
	ld	bc, #STACK_TOP - 0x3010
stk_fill:
	ld	(hl), #0xA5
	inc	hl
	dec	bc
	ld	a, b
	or	a, c
	jr	nz, stk_fill

	;; обнулить _MUSIC: там кольцо и счётчики плеера, и до первого mus_play их читает
	;; прерывание — иначе оно играет мусор и врёт диагностика (недоборы «с рождения»)
	ld	hl, #s__MUSIC
	ld	bc, #l__MUSIC
	call	zero_mem

	;; обнулить _DATA, _BSS, _KDATA; скопировать _INITIALIZER -> _INITIALIZED
	ld	hl, #s__DATA
	ld	bc, #l__DATA
	call	zero_mem
	ld	hl, #s__BSS
	ld	bc, #l__BSS
	call	zero_mem
	ld	hl, #s__KDATA
	ld	bc, #l__KDATA
	call	zero_mem
	ld	bc, #l__INITIALIZER
	ld	a, b
	or	a, c
	jr	z, init_done
	ld	de, #s__INITIALIZED
	ld	hl, #s__INITIALIZER
	ldir
init_done:
	ld	a, (_pack_total)	; вшитых пакетов — все (бой убирает GEO.PAK, res.h GEO_PACK)
	ld	(_pack_count), a
	call	gsinit

	ld	a, #IM2_I
	ld	i, a
	im	2

	;; запуск — банк 11 (src/kernel/boot.c): инициализация, затем ui_run
	ld	e, #b_boot
	ld	hl, #_boot
	call	___sdcc_bcall_ehl

	;; boot вернулся — выйти с кодом 0 (в эмуляторе), иначе стоять
	ld	bc, #0xFAAF
	xor	a
	out	(c), a
halt_forever:
	di
	halt
	jr	halt_forever

;; HL = адрес, BC = длина
zero_mem:
	ld	a, b
	or	a, c
	ret	z
	ld	(hl), #0
	dec	bc
	ld	a, b
	or	a, c
	ret	z
	ld	e, l
	ld	d, h
	inc	de
	ldir
	ret

;; Авария: сообщение в отладочный порт эмулятора, выход с кодом #EE.
;; Стек дошёл до кольца музыки: дальше подкачка и прерывание затрут адреса возврата
stack_panic:
	ld	hl, #stack_msg
	ld	bc, #0xF8AF
	jr	panic_loop

panic:
	ld	hl, #panic_msg
	ld	bc, #0xF8AF
panic_loop:
	ld	a, (hl)
	or	a
	jr	z, panic_exit
	out	(c), a
	inc	hl
	jr	panic_loop
panic_exit:
	ld	b, #0xFA
	ld	a, #0xEE
	out	(c), a
panic_halt:
	halt
	jr	panic_halt
panic_msg:
	.ascii	"\nPANIC: RST 0\n"
	.db	0
stack_msg:
	.ascii	"\nPANIC: stack hit music ring\n"
	.db	0

;; Кадровое прерывание: счётчик кадров, защёлка ввода (input.s). Win2 и Win3 не
;; трогаются; C не вызывается — IX/IY не портятся.
;;
;; Сплит-экран боя (17_battle_render.md §3): в TSConf INT_LINE приходит на КАЖДОЙ строке, а
;; прерывание на заданной строке — это кадровое (VSInt). Поэтому сплит делает одно прерывание,
;; дважды за кадр переставляющее себя: на строке разреза ставит смещения панели, в гашении —
;; смещения карты (и там же обычная работа кадра).
;; Глобальная — только ради файла меток: эмулятор берёт оттуда адрес обработчика для ловушки
;; ISR STACK (раньше был зашит #0196 и после правок ядра ловушка молча не работала)
isr_frame::
	push	af
	push	bc
	push	de
	push	hl
	;; сторож стека: до кольца музыки осталось меньше страницы — дальше только порча
	ld	hl, #0
	add	hl, sp
	ld	a, h
	cp	a, #STACK_GUARD
	jr	nc, isr_ok
	jp	stack_panic
isr_ok:
	ld	a, (_split_on)
	or	a
	jr	z, frame_work
	ld	a, (_split_phase)
	or	a
	jr	z, split_go
	dec	a
	jr	z, frame_work		; фаза 1: гашение — смещения карты и работа кадра
	dec	a			; фаза 2 (A = 0): панель кончилась — палитра вспышки,
	jp	fl_isr			; фаза 3: незадолго до разреза — палитра обратно
split_go:
	ld	a, (_split_mark)	; метка луча (глобус, globe.s blit): только фаза — запись GYOffs
	or	a			;   перезагрузила бы счётчик строк, и опоздавшее прерывание
	jr	z, split_offs		;   сдвинуло бы низ экрана на строку
	xor	a, a
	jr	split_ph
split_offs:
	ld	a, #SCR_PAGE		; фаза 0: строка разреза — панель в основном холсте
	ld	bc, #0x01AF		; VPage
	out	(c), a
	ld	a, (_split_gx)		;   и её смещения
	ld	bc, #0x02AF
	out	(c), a
	ld	a, (_split_gy)
	ld	bc, #0x04AF
	out	(c), a
	xor	a, a
	ld	bc, #0x03AF
	out	(c), a
	ld	bc, #0x05AF
	out	(c), a
split_ph:
	inc	a
	ld	(_split_phase), a
	ld	hl, (_vblank_line)	; следующее прерывание — до начала картинки
	ld	a, (_flash_req)
	dec	a
	jr	nz, 1$
	ld	a, #2			; заказана вспышка: сначала — строка после панели
	ld	(_split_phase), a
	ld	hl, #FL_ON_LINE
1$:	call	set_vsint
	ld	b, #20			; переждать сигнал INT: иначе он застанет нас сразу после
split_wait:				; reti и обработчик отработает второй раз, вернув карту
	nop
	djnz	split_wait
	jr	frame_done
frame_work:
	;; Сплит: смещения карты и следующий разрез ставятся ПЕРВЫМИ. Ввод (спрайт курсора в
	;; S-file) и музыка (до сотни записей в чип) занимают заметное время, и если делать их
	;; раньше, установка смещений съезжает за начало картинки — изображение дрожит, особенно
	;; когда мышь движется (17 §3).
	ld	a, (_split_on)
	or	a
	jr	z, frame_count
	call	set_map_offs		; бой: вернуть смещения карты до начала картинки
	xor	a, a
	ld	(_split_phase), a
	ld	hl, (_split_line)	; следующее прерывание — на строке разреза
	ld	a, (_flash_req)
	cp	a, #2
	jr	nz, 1$
	inc	a			; кадр вспышки идёт: палитру вернуть за FL_LEAD строк до разреза
	ld	(_flash_req), a
	ld	(_split_phase), a
	ld	de, #-FL_LEAD
	add	hl, de
1$:	call	set_vsint
frame_count:
	ld	hl, (_frames)
	inc	hl
	ld	(_frames), hl
	ld	a, (_input_on)
	or	a
	call	nz, input_isr
	ld	a, (_mus_state)
	dec	a
	call	z, mus_isr		; 1 — играет: отдать чипу кадр музыки
	call	sfx_isr			; эффекты (sfx_s.s): после музыки — канал C общего AY за ними
frame_done:
	pop	hl
	pop	de
	pop	bc
	pop	af
	ei
	reti

;; HL = строка прерывания (0..319)
set_vsint:
	ld	bc, #0x23AF		; VSIntL
	out	(c), l
	ld	bc, #0x24AF		; VSIntH
	out	(c), h
	ret

;; Вспышка взрыва только на карте (Map::draw, _flashScreen: каждая точка карты — первый цвет своего блока
;; из 16, один кадр; панель — отдельная поверхность и не мигает). У нас 256 цветов в одной CRAM, поэтому
;; палитра вспышки стоит от строки FL_ON_LINE (панель кончилась, строка 76 + 200) до FL_LEAD строк перед
;; разрезом следующего кадра — ровно один кадр карты. flash_req: 1 — заказал бой (bfx.c fx_blast), 2 —
;; палитра вспышки в CRAM (фаза 2 сплита), 3 — кадр карты идёт (фаза 3 вернёт палитру), 0 — показана.
;; CRAM пишется процессором через окно FMAddr на #C000 (как S-file курсора, input.s cur_spr; в Win3 на это
;; время — SCRATCH_PAGE, запись попадает и в ОЗУ под окном): DMA тут нельзя — прерывание застало бы
;; основную программу посреди записи регистров DMA. Палитра — из dma_palette (её копия CRAM).
;; A = 0 — фаза 2 (вспышка), иначе — фаза 3 (палитра обратно)
fl_isr:
	ld	e, a
	ld	a, (win3_real)
	push	af
	ld	a, #SCRATCH_PG
	ld	(win3_real), a
	ld	bc, #0x13AF		; Page3
	out	(c), a
	ld	bc, #0x15AF		; FMAddr: FM_EN | #C — CRAM на #C000..#C1FF
	ld	a, #0x1C
	out	(c), a
	ld	hl, #_dma_palette
	ld	a, e
	ld	de, #0xC000
	or	a, a
	jr	nz, 3$
	ld	b, #16
1$:	push	bc
	ld	c, (hl)
	inc	hl
	ld	a, (hl)			; A:C — первый цвет блока
	ld	b, #16
2$:	ex	de, hl
	ld	(hl), c
	inc	hl
	ld	(hl), a
	inc	hl
	ex	de, hl
	djnz	2$
	ld	bc, #31
	add	hl, bc			; первый цвет следующего блока
	pop	bc
	djnz	1$
	ld	bc, #0x0102		; дальше фаза 1, flash_req 2
	ld	hl, (_vblank_line)
	jr	4$
3$:	ld	bc, #512
	ldir				; BC = 0: фаза 0, flash_req 0
	ld	hl, (_split_line)
4$:	ld	a, c
	ld	(_flash_req), a
	ld	a, b
	ld	(_split_phase), a
	call	set_vsint
	ld	bc, #0x15AF
	xor	a, a
	out	(c), a
	pop	af
	ld	(win3_real), a
	ld	bc, #0x13AF
	out	(c), a
	jp	frame_done

	.area	_DATA
_frames::	.ds	2		; кадров с запуска (ui.c, newgame.c)
_input_on::	.ds	1		; 1 — защёлка ввода включена (ставит boot после input_init)
_split_gx::	.ds	1		; сплит боя: смещения панели
_split_gy::	.ds	1
_map_gx::	.ds	2		; смещения карты
_map_gy::	.ds	2
_split_line::	.ds	2		; строка разреза
_vblank_line::	.ds	2		; строка возврата смещений карты (до картинки)
_split_phase::	.ds	1		; 0 — следующее прерывание на строке разреза, 1 — в гашении
_split_on::	.ds	1		; 1 — сплит включён (бой)
_split_mark::	.ds	1		; 1 — только метка луча (фаза), без смещений (глобус)
_map_canvas::	.ds	1		; холст карты: сдвиг страниц от основного (0 — #10, #80 — #90)
_flash_req::	.ds	1		; вспышка взрыва (fl_isr выше): 1 — заказана, 0 — показана
	.area	_CODE

SCR_PAGE	= 0x10			; основной холст (map.h SCREEN_PAGE)
SCRATCH_PG	= 0x0F			; map.h SCRATCH_PAGE
FL_ON_LINE	= 280			; панель кончается на строке 76 + 200 - 1
FL_LEAD		= 16			; запись 512 байт CRAM (ldir) — ~12 строк на 14 МГц

;; Холст и смещения карты боя в начале кадра (9 бит на регистр). Холст — сдвигом от основного:
;; в _DATA при старте 0, и глобус (метка луча) его не ставит — экран остаётся на #10
set_map_offs:
	ld	a, (_map_canvas)
	add	a, #SCR_PAGE
	ld	bc, #0x01AF		; VPage
	out	(c), a
	ld	hl, (_map_gx)
	ld	bc, #0x02AF		; GXOffsL
	out	(c), l
	ld	bc, #0x03AF		; GXOffsH
	out	(c), h
	ld	hl, (_map_gy)
	ld	bc, #0x04AF		; GYOffsL
	out	(c), l
	ld	bc, #0x05AF		; GYOffsH
	out	(c), h
	ret

isr_nop:
	ei
	reti

	.area	_GSINIT
gsinit:
	.area	_GSFINAL
	ret
