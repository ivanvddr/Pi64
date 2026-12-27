/*
 * Questo file fa parte del progetto Pi64.
 *
 * Rilasciato sotto licenza GNU General Public License v3.0.
 */
// Cartucce .crt: parser, banchi ROM, linee EXROM/GAME e registri in $DE00-$DFFF.
// Tipi: 0 (normale 8K/16K/Ultimax), 5 (Ocean), 15 (C64 Game System), 19 (Magic Desk), 32 (EasyFlash).
//
// Non dipende da Arduino (si prova anche su PC): la ROM viene salvata a blocchi da 8 KB
// tramite una callback, che su Pico scrive in flash (vedi CartFlash.cpp).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "hot.h"

#define CART_MAX_BANKS 128

// Legge 'len' byte del file .crt a partire da 'offset'
typedef bool (*CartReadFn)(void* ctx, uint32_t offset, uint8_t* dst, uint16_t len);
// Salva il blocco da 8 KB numero 'slot' e restituisce dove resta leggibile (nullptr = spazio finito)
typedef const uint8_t* (*CartStoreFn)(void* ctx, uint32_t slot, const uint8_t* data8k);

class Cartridge {
public:
  enum Type : uint16_t { NORMAL = 0, OCEAN = 5, GAME_SYSTEM = 15, MAGIC_DESK = 19, EASYFLASH = 32 };

  // 'work' = buffer temporaneo di 8 KB. Ritorna nullptr se ok, altrimenti il messaggio d'errore.
  const char* load(CartReadFn read, void* readCtx, uint32_t fileSize,
                   CartStoreFn store, void* storeCtx, uint8_t* work);
  void eject();
  void reset();                      // stato di accensione: banco 0 e linee dell'header

  bool     active()   const { return _active; }
  uint16_t type()     const { return _type; }
  bool     exromLow() const { return _exromLow; }
  bool     gameLow()  const { return _gameLow; }

  // Banco corrente visto in ROML ($8000) e ROMH ($A000 oppure $E000). Senza chip: $FF.
  inline uint8_t readL(uint16_t addr) const { return _romL ? _romL[addr & 0x1FFF] : 0xFF; }
  inline uint8_t readH(uint16_t addr) const { return _romH ? _romH[addr & 0x1FFF] : 0xFF; }

  // $DE00-$DFFF. ioWrite ritorna true se sono cambiate le linee: va rifatta la mappa di memoria.
  uint8_t ioRead(uint16_t addr);
  bool    ioWrite(uint16_t addr, uint8_t value);

private:
  bool     _active = false;
  uint16_t _type = 0;
  bool     _hdrExromLow = false, _hdrGameLow = false;
  bool     _exromLow = false, _gameLow = false;
  uint8_t  _bank = 0;
  const uint8_t* _romL = nullptr;
  const uint8_t* _romH = nullptr;
  const uint8_t* _lo[CART_MAX_BANKS] = {};
  const uint8_t* _hi[CART_MAX_BANKS] = {};
  uint8_t  _ram[256] = {};           // RAM di EasyFlash in $DF00

  void selectBank(uint8_t bank);
};

extern Cartridge g_cart;
