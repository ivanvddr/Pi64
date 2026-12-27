/*
 * Questo file fa parte del progetto Pi64.
 *
 * Rilasciato sotto licenza GNU General Public License v3.0.
 */
#include "CartFlash.h"
#include "Cartridge.h"
#include <string.h>
#include "hardware/flash.h"
#include "hardware/regs/addressmap.h"

extern "C" uint8_t __flash_binary_end;   // fine dello sketch in flash
extern "C" uint8_t _FS_start;            // inizio del filesystem

static const uint8_t* flashStore(void*, uint32_t slot, const uint8_t* data) {
  const uintptr_t base = ((uintptr_t)&__flash_binary_end + FLASH_SECTOR_SIZE - 1) & ~(uintptr_t)(FLASH_SECTOR_SIZE - 1);
  const uintptr_t dst = base + slot * 0x2000u;
  if (dst + 0x2000u > (uintptr_t)&_FS_start) return nullptr;

  // Stessa cartuccia dell'ultima volta: non si riscrive (piu' veloce, meno usura)
  if (memcmp((const void*)dst, data, 0x2000) != 0) {
    const uint32_t off = (uint32_t)(dst - XIP_BASE);
    noInterrupts();                      // durante la scrittura non si puo' eseguire dalla flash
    flash_range_erase(off, 0x2000);
    flash_range_program(off, data, 0x2000);
    interrupts();
  }
  return (const uint8_t*)dst;
}

static bool fileRead(void* ctx, uint32_t off, uint8_t* dst, uint16_t len) {
  File& f = *(File*)ctx;
  return f.seek(off) && f.read(dst, len) == (int)len;
}

const char* cartLoadFromFile(File& f) {
  uint8_t* work = (uint8_t*)malloc(0x2000);      // deve stare in RAM
  if (!work) return "NO MEMORY";
  const char* err = g_cart.load(fileRead, &f, f.size(), flashStore, nullptr, work);
  free(work);
  if (err) g_cart.eject();
  else Serial.printf("CRT loaded: type %u\n", g_cart.type());
  return err;
}
