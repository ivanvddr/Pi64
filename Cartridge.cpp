/*
 * Questo file fa parte del progetto Pi64.
 *
 * Rilasciato sotto licenza GNU General Public License v3.0.
 */
#include "Cartridge.h"
#include <string.h>

Cartridge g_cart;

static uint16_t be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t* p) { return ((uint32_t)be16(p) << 16) | be16(p + 2); }

void Cartridge::eject() {
  _active = false;
  _romL = _romH = nullptr;
  memset(_lo, 0, sizeof(_lo));
  memset(_hi, 0, sizeof(_hi));
}

void Cartridge::selectBank(uint8_t bank) {
  _bank = bank & (CART_MAX_BANKS - 1);
  _romL = _lo[_bank];
  _romH = _hi[_bank];
  // Ocean: l'unico chip del banco compare sia in $8000 sia in $A000
  if (_type == OCEAN) {
    const uint8_t* p = _romL ? _romL : _romH;
    _romL = _romH = p;
  }
}

void Cartridge::reset() {
  if (!_active) return;
  memset(_ram, 0, sizeof(_ram));
  if (_type == EASYFLASH) { _exromLow = false; _gameLow = true; }   // boot in Ultimax
  else                    { _exromLow = _hdrExromLow; _gameLow = _hdrGameLow; }
  selectBank(0);
}

const char* Cartridge::load(CartReadFn read, void* rctx, uint32_t size,
                            CartStoreFn store, void* sctx, uint8_t* work) {
  eject();
  uint8_t h[0x40];
  if (size < sizeof(h) || !read(rctx, 0, h, sizeof(h)) || memcmp(h, "C64 CARTRIDGE   ", 16) != 0)
    return "NOT A CRT FILE";

  uint32_t off = be32(h + 0x10);
  if (off < 0x40) off = 0x40;
  _type = be16(h + 0x16);
  _hdrExromLow = h[0x18] == 0;
  _hdrGameLow  = h[0x19] == 0;
  if (_type != NORMAL && _type != OCEAN && _type != GAME_SYSTEM && _type != MAGIC_DESK && _type != EASYFLASH)
    return "UNSUPPORTED CRT TYPE";

  uint32_t slot = 0;
  while (off + 16 <= size) {
    uint8_t c[16];
    if (!read(rctx, off, c, sizeof(c))) return "CRT READ ERROR";
    if (memcmp(c, "CHIP", 4) != 0) break;
    const uint32_t packet = be32(c + 4);
    const uint16_t kind = be16(c + 8), bank = be16(c + 10), load = be16(c + 12), len = be16(c + 14);
    if (packet < 16u + (kind == 1 ? 0u : len) || off + packet > size) return "CRT TRUNCATED";

    if (kind != 1 && len) {                                  // 1 = chip RAM senza dati
      if (bank >= CART_MAX_BANKS || len > 0x4000) return "CRT BAD CHIP";
      for (uint32_t part = 0; part < len; part += 0x2000) {
        const uint16_t n = (len - part > 0x2000) ? 0x2000 : (uint16_t)(len - part);
        memset(work, 0xFF, 0x2000);
        if (!read(rctx, off + 16 + part, work, n)) return "CRT READ ERROR";
        if (n == 0x1000) memcpy(work + 0x1000, work, 0x1000);   // ROM da 4 KB: si ripete
        const uint8_t* p = store(sctx, slot, work);
        if (!p) return "CRT TOO BIG";
        slot++;
        const bool high = part != 0 || load >= 0xA000;
        (high ? _hi : _lo)[bank] = p;
      }
    }
    off += packet;
  }
  if (!slot) return "CRT WITHOUT ROM";
  _active = true;
  reset();
  return nullptr;
}

HOT uint8_t Cartridge::ioRead(uint16_t addr) {
  if (!_active) return 0xFF;
  if (_type == EASYFLASH && addr >= 0xDF00) return _ram[addr & 0xFF];
  if (_type == GAME_SYSTEM && addr < 0xDF00) selectBank(0);
  return 0xFF;
}

HOT bool Cartridge::ioWrite(uint16_t addr, uint8_t value) {
  if (!_active) return false;
  const bool io1 = addr < 0xDF00;
  const bool oldExrom = _exromLow, oldGame = _gameLow;

  switch (_type) {
    case OCEAN:
      if (io1) selectBank(value & 0x3F);
      break;
    case GAME_SYSTEM:
      if (io1) selectBank(addr & 0x3F);          // il banco e' nell'indirizzo, non nel dato
      break;
    case MAGIC_DESK:
      if (io1) {
        _exromLow = (value & 0x80) == 0;         // bit 7 = cartuccia esclusa
        selectBank(value & 0x7F);
      }
      break;
    case EASYFLASH:
      if (!io1) { _ram[addr & 0xFF] = value; break; }
      if (addr & 0x02) {                         // $DE02: controllo (bit 2 = modo, 1 = EXROM, 0 = GAME)
        _exromLow = (value & 0x02) != 0;
        _gameLow  = (value & 0x04) ? (value & 0x01) != 0 : true;
      } else {
        selectBank(value & 0x3F);                // $DE00: banco
      }
      break;
    default:
      break;
  }
  return oldExrom != _exromLow || oldGame != _gameLow;
}
