// Огонь в ответ и общие помощники ИИ (breact.c, банк 15) — для bai.c.
#ifndef BREACT_H
#define BREACT_H
#include <stdint.h>
#include "bai.h"
#include "bitems.h"
#include "rules.h"
#include "vision.h"
void ai_show(const aictx_t *c, uint8_t i, const unit_t *u) __banked;   // запись юнита для вида
uint8_t ai_gun(const aictx_t *c, uint8_t a, bitem_t *b, uint8_t *right, r_items_t *w) __banked;
uint8_t ai_club(const aictx_t *c, uint8_t a, bitem_t *b, uint8_t *right, r_items_t *w) __banked;
void ai_fire(const aictx_t *c, uint8_t a, unit_t *u, const vu_t *t, uint8_t act, uint8_t cost,
	     uint8_t right, const bitem_t *b, const r_items_t *w) __banked;
uint8_t ai_reach(const unit_t *u, uint8_t d, const unit_t *t, uint8_t *hit) __banked;
uint8_t ai_modds(const aictx_t *c, const unit_t *u, uint8_t a, uint8_t tg, uint8_t nv, uint8_t ag) __banked;
#endif
