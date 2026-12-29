/*
 * Questo file fa parte del progetto Pi64.
 *
 * Rilasciato sotto licenza GNU General Public License v3.0.
 */
#include "DiskAutostart.h"
#include <string.h>
#include "cpu.h"

enum { AS_OFF, AS_LOAD, AS_RUN };
static uint8_t g_state = AS_OFF;

void autostartArm() { g_state = AS_LOAD; }

// Vero solo se l'editor del KERNAL aspetta un tasto subito sotto "READY.".
// Il controllo su READY. evita di digitare RUN dentro un gioco partito da solo che usa l'editor.
static bool basicReady(cpu& c) {
  const uint16_t pc = c.getPC();
  if (pc < 0xE5CD || pc > 0xE5D5 || !(c.memory[1] & 0x02) || c.memory[0xC6] != 0) return false;
  const uint16_t line = (uint16_t)(c.memory[0xD1] | (c.memory[0xD2] << 8));
  static const uint8_t ready[6] = { 18, 5, 1, 4, 25, 46 };            // "READY." in codici video
  return line >= 40 && memcmp(&c.memory[line - 40], ready, sizeof(ready)) == 0;
}

static void type(cpu& c, const char* keys) {                          // massimo 10 tasti
  const uint8_t n = (uint8_t)strlen(keys);
  memcpy(&c.memory[0x0277], keys, n);
  c.memory[0xC6] = n;
}

void autostartService(cpu& c) {
  if (g_state == AS_OFF || !basicReady(c)) return;
  if (g_state == AS_LOAD) {
    type(c, "L\xCF\"*\",8,1\r");         // L + shift-O = LOAD: la riga intera sta in 10 tasti
    g_state = AS_RUN;
  } else {
    type(c, "RUN\r");
    g_state = AS_OFF;
  }
}
