/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
#include "DiskMenu.h"

#if DISK_ENABLE
#include <TFT_eSPI.h>
#include <string.h>
#include "DiskService.h"
#include "VideoCore.h"
#include "FunduinoJoystick.h"

extern TFT_eSPI tft;
extern FunduinoJoystick* joystick1;
extern volatile bool joystickInputDisabled;

#define MENU_W        320
#define MENU_H        240
#define MENU_ROWS     10            // righe visibili
#define MENU_Y0       26
#define MENU_ROW_H    18
#define MENU_NAME_MAX 24            // caratteri visibili (testo a 12 px)

static bool     g_enabled = false, g_open = false, g_armed = false;
static uint8_t  g_sel = 0, g_top = 0, g_combo = 0, g_released = 0;
static uint32_t g_nextRepeat = 0;
static bool     g_lastUp = false, g_lastDown = false;
static char     g_status[32] = "";

void diskMenuEnable(bool en) { g_enabled = en; }
bool diskMenuIsOpen() { return g_open; }

static inline void waitTftIdle() { while (tft.dmaBusy()) uiAudioPoll(); }

static uint8_t totalRows() { return diskCount() + 1; }            // riga 0 = nessun disco / eject

static void drawRow(uint8_t i) {
  if (i < g_top || i >= g_top + MENU_ROWS || i >= totalRows()) return;
  int y = MENU_Y0 + (i - g_top) * MENU_ROW_H;
  bool sel = (i == g_sel);
  tft.fillRect(0, y, MENU_W, MENU_ROW_H, sel ? TFT_CYAN : TFT_BLUE);
  tft.setTextColor(sel ? TFT_BLUE : TFT_WHITE);
  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(2);
  char line[MENU_NAME_MAX + 4];
  if (i == 0) {
    snprintf(line, sizeof(line), "%s", diskMountedIndex() >= 0 ? "[ EJECT DISK ]" : "[ NO DISK ]");
  } else {
    const char* n = diskName(i - 1);
    bool mounted = (diskMountedIndex() == (int)(i - 1));
    snprintf(line, sizeof(line), "%c%.*s", mounted ? '*' : ' ', MENU_NAME_MAX - 1, n);
  }
  tft.drawString(line, 4, y + 1, 1);
  tft.setTextSize(1);
}

static void drawAll() {
  waitTftIdle();
  tft.fillRect(0, 0, MENU_W, MENU_H, TFT_BLUE);
  tft.fillRect(0, 0, MENU_W, 22, TFT_NAVY);
  tft.setTextColor(TFT_YELLOW);
  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(2);
  tft.drawString("SELECT D64 DISK", 4, 3, 1);
  tft.setTextSize(1);
  if (totalRows() > MENU_ROWS) {
    char b[16]; snprintf(b, sizeof(b), "%u/%u", g_sel, totalRows() - 1);
    tft.setTextDatum(TR_DATUM);
    tft.drawString(b, MENU_W - 4, 8, 1);
    tft.setTextDatum(TL_DATUM);
  }
  for (uint8_t i = g_top; i < g_top + MENU_ROWS && i < totalRows(); i++) drawRow(i);
  if (diskCount() == 0) {
    tft.setTextColor(TFT_YELLOW);
    tft.setTextSize(1);
    tft.drawString("No .d64 files found in", 4, MENU_Y0 + 24, 1);
    tft.drawString(DISK_DIR, 4, MENU_Y0 + 36, 1);
  } else if (diskListTruncated()) {
    tft.setTextColor(TFT_YELLOW);
    tft.drawString("(list truncated)", 220, 208, 1);
  }
  tft.setTextColor(TFT_CYAN);
  tft.setTextSize(1);
  tft.drawString("UP/DOWN: choose    FIRE: mount", 4, 214, 1);
  tft.drawString("LEFT or SKIP: cancel", 4, 226, 1);
  if (g_status[0]) { tft.setTextColor(TFT_YELLOW); tft.drawString(g_status, 160, 226, 1); }
}

static void drawMessage(const char* m) {
  waitTftIdle();
  tft.fillRect(0, 0, MENU_W, MENU_H, TFT_BLUE);
  tft.setTextColor(TFT_WHITE);
  tft.setTextDatum(MC_DATUM);
  tft.setTextSize(2);
  tft.drawString(m, MENU_W / 2, MENU_H / 2, 1);
  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);
}

static void moveSel(int d) {
  int n = totalRows();
  int s = (int)g_sel + d;
  if (s < 0) s = n - 1;
  if (s >= n) s = 0;
  uint8_t old = g_sel, oldTop = g_top;
  g_sel = (uint8_t)s;
  if (g_sel < g_top) g_top = g_sel;
  if (g_sel >= g_top + MENU_ROWS) g_top = g_sel - MENU_ROWS + 1;
  waitTftIdle();
  if (g_top != oldTop) drawAll();                                   // scroll: ridisegna la lista
  else { drawRow(old); drawRow(g_sel); }
}

static void openMenu() {
  g_open = true;                                                    // da qui core1 non presenta piu' frame
  joystickInputDisabled = true;                                     // il joystick non deve "digitare" nel BASIC
  g_armed = false; g_released = 0; g_status[0] = 0;
  g_lastUp = g_lastDown = false;
  drawMessage("READING DISKS...");
  diskRequestList();
  int m = diskMountedIndex();
  g_sel = (m >= 0) ? (uint8_t)(m + 1) : 0;
  g_top = (g_sel >= MENU_ROWS) ? g_sel - MENU_ROWS + 1 : 0;
  drawAll();
}

static void closeMenu() {
  waitTftIdle();
  tft.fillRect(0, 0, MENU_W, MENU_H, TFT_BLACK);                    // il prossimo frame C64 ridisegna y<200
  tft.setTextDatum(TL_DATUM);
  tft.setTextSize(1);
  joystickInputDisabled = false;
  g_open = false;
  g_combo = 0;
}

void diskMenuService() {
  if (!g_enabled) return;
  const uint8_t joy = joystick1 ? joystick1->read() : 0xFF;         // bit = 0: premuto
  const bool up = !(joy & 0x01), down = !(joy & 0x02), left = !(joy & 0x04), right = !(joy & 0x08), fire = !(joy & 0x10);
  const bool skip = digitalRead(SKIP_BUTTON_PIN) == LOW;

  if (!g_open) {                                                    // FIRE + SKIP per ~50 ms
    joystickInputDisabled = skip;                                   // SKIP premuto per primo: il joystick non digita nel BASIC
    if (fire && skip) { if (++g_combo >= 25) { g_combo = 0; openMenu(); } }
    else g_combo = 0;
    return;
  }

  if (!g_armed) {                                                   // aspetta che si rilascino i tasti della combinazione
    if (!fire && !skip && !up && !down && !left && !right) { if (++g_released >= 15) g_armed = true; }
    else g_released = 0;
    return;
  }

  if (skip || left) { closeMenu(); return; }
  if (fire) {
    bool ok;
    if (g_sel == 0) { if (diskMountedIndex() < 0) { closeMenu(); return; } drawMessage("EJECTING..."); ok = diskRequestEject(); }
    else            { drawMessage("MOUNTING...");               ok = diskRequestMount(g_sel - 1); }
    (void)ok;                                                       // l'esito arriva come messaggio OSD dal core0
    closeMenu();
    return;
  }

  const uint32_t now = millis();
  if (up || down) {
    bool fresh = (up && !g_lastUp) || (down && !g_lastDown);
    if (fresh || (int32_t)(now - g_nextRepeat) >= 0) {
      moveSel(up ? -1 : +1);
      g_nextRepeat = now + (fresh ? 350 : 90);
    }
  }
  g_lastUp = up; g_lastDown = down;
  (void)right;
}
#endif  // DISK_ENABLE
