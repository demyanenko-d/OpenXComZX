// Файловые сервисы «BIOS» (банк 9: для save.c и сохранения боя bsave.c). Блок запроса лежит в Win1; эмулятор
// (unreal/Unreal/app/oxz_test.cpp, bios_call) читает его по адресу CPU,
// выполняет команду с физической памятью и пишет статус обратно (сбросив кэш).
// Без службы (реальное железо: порты молчат, статус остаётся BIOS_NONE) — файлы-слоты на SD-карте
// (12 §3.1): OXZ/SAVES/<UFO|TFTD>/Snnn.SAV фиксированного размера кладёт сборка карты (tools/dist.ps1),
// игра пишет и читает их секторы на месте (fat.c fat_write / fat_read), FAT не меняется. Нет карты или
// файла — снова BIOS_NONE: вызывающий держит слот в памяти, как раньше.
#include <stdint.h>
#include <string.h>
#include "tsconf.h"
#include "res.h"
#include "far.h"
#include "fat.h"
#include "bios.h"

typedef struct {
	uint8_t cmd, status, slot, game;
	uint8_t page, pad;
	uint16_t offs;
	uint16_t len;
	uint16_t result;
} bios_req_t;

static volatile bios_req_t req;


// Слот на карте: «OXZ/SAVES/TFTD/S105.SAV»
static uint8_t sd_slot(uint8_t slot, fat_file_t *f)
{
	char p[24];
	strcpy(p, res_game() == 2 ? "OXZ/SAVES/TFTD/S000.SAV" : "OXZ/SAVES/UFO/S000.SAV");
	char *d = p + (res_game() == 2 ? 16 : 15);
	d[0] = (char)('0' + slot / 100); d[1] = (char)('0' + slot / 10 % 10); d[2] = (char)('0' + slot % 10);
	return fat_ok && fat_open(p, f) == FAT_OK;
}

static uint8_t sd_file(uint8_t cmd, uint8_t slot, far_t mem, uint16_t len, uint16_t *result)
{
	fat_file_t f;
	if (!sd_slot(slot, &f)) return BIOS_NONE;
	if (cmd == BIOS_WRITE) {                 // целыми секторами: хвост — что лежит в памяти за данными
		uint32_t n = ((uint32_t)len + 511) & ~511ul;
		if (n > f.size) return BIOS_IOERR;
		if (fat_write(&f, 0, mem, n) != FAT_OK) return BIOS_IOERR;
		if (result) *result = len;
		return BIOS_OK;
	}
	if (cmd == BIOS_READ) {
		if (len > f.size) len = (uint16_t)f.size;
		if (fat_read(&f, 0, mem, len) != FAT_OK) return BIOS_IOERR;
		// слот кампании без сигнатуры — пустой (файл на карте есть всегда); куски боя сверяет их сумма
		if (slot < 100 && len >= 4) {
			uint8_t m[4];
			far_read(mem, m, 4);
			if (!(m[0] | m[1] | m[2] | m[3])) return BIOS_NOFILE;
		}
		if (result) *result = len;
		return BIOS_OK;
	}
	if (cmd == BIOS_DELETE) {                // первый сектор — нулями: слот снова пустой
		uint8_t z[512];
		memset(z, 0, sizeof z);
		return fat_write(&f, 0, near_phys(z), 512) == FAT_OK ? BIOS_OK : BIOS_IOERR;
	}
	if (result) *result = (uint16_t)f.size;  // BIOS_SIZE
	return BIOS_OK;
}

uint8_t bios_file(uint8_t cmd, uint8_t slot, far_t mem, uint16_t len, uint16_t *result) __banked
{
	uint16_t a = (uint16_t)&req;
	req.cmd = cmd;
	req.status = BIOS_NONE;
	req.slot = slot;
	req.game = res_game();
	req.page = FAR_PAGE(mem);
	req.offs = FAR_OFFS(mem);
	req.len = len;
	req.result = 0;
	OXZ_BIOS_LO = (uint8_t)a;
	OXZ_BIOS_HI = (uint8_t)(a >> 8);
	OXZ_BIOS_CMD = cmd;
	uint8_t st = req.status;
	if (st == BIOS_NONE) return sd_file(cmd, slot, mem, len, result);   // службы нет — карта
	if (result) *result = req.result;
	return st;
}
