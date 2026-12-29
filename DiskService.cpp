/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
#include "DiskService.h"

#if DISK_ENABLE
#include <LittleFS.h>
#include <SD.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "hardware/sync.h"
#include "cpu.h"
#include "Loader.h"
#include "D64Drive.h"
#include "DiskAutostart.h"
#include "DiskMenu.h"
#include "VideoCore.h"

extern cpu    cpu;
extern Loader loader;

enum { REQ_NONE = 0, REQ_LIST, REQ_MOUNT, REQ_EJECT };

static char     g_names[DISK_MAX_FILES][DISK_NAME_LEN];
static uint8_t  g_count = 0;
static bool     g_truncated = false;
static int      g_mounted = -1;                       // indice in g_names (valido finche' non si rilegge l'elenco)
static char     g_mountedName[DISK_NAME_LEN];
static File     g_file;
static bool     g_enabled = false;

static volatile uint8_t g_req = REQ_NONE, g_arg = 0, g_res = 0;   // casella postale core1 -> core0

// ---------------------------------------------------------------------------------------------
// Lettura settori dal file aperto (solo core0)
// ---------------------------------------------------------------------------------------------
static bool fileRead(void*, uint32_t off, uint8_t* dst, uint16_t len) {
  if (!g_file) return false;
  if (!g_file.seek(off)) return false;
  return g_file.read(dst, len) == (int)len;
}

// ---------------------------------------------------------------------------------------------
// Elenco dei .d64
// ---------------------------------------------------------------------------------------------
static void addName(const char* name) {
  size_t n = strlen(name);
  if (n < 5 || n >= DISK_NAME_LEN || name[0] == '.') return;           // "._x.d64" dei Mac, nomi troppo lunghi
  if (strcasecmp(name + n - 4, ".d64") != 0) return;
  if (g_count >= DISK_MAX_FILES) { g_truncated = true; return; }
  strcpy(g_names[g_count++], name);
}

static void sortNames() {                                               // insertion sort, senza maiuscole/minuscole
  for (uint8_t i = 1; i < g_count; i++) {
    char tmp[DISK_NAME_LEN]; strcpy(tmp, g_names[i]);
    int j = i - 1;
    while (j >= 0 && strcasecmp(g_names[j], tmp) > 0) { strcpy(g_names[j + 1], g_names[j]); j--; }
    strcpy(g_names[j + 1], tmp);
  }
}

static bool ensureFs() {
  if (loader.isFilesystemReady()) return true;
  return loader.initFilesystem(FS_SD);                                  // SD, con ripiego su LittleFS
}

static void scanDir() {
  g_count = 0; g_truncated = false;
  if (!ensureFs()) { Serial.println("[DISK] filesystem non disponibile"); return; }
  if (loader.getCurrentFilesystem() == FS_LITTLEFS) {
    Dir dir = LittleFS.openDir(DISK_DIR);
    while (dir.next()) {
      if (dir.isDirectory()) continue;
      String n = dir.fileName();
      addName(n.c_str());
    }
  } else {
    File d = SD.open(DISK_DIR);
    if (!d || !d.isDirectory()) { Serial.printf("[DISK] cartella %s non trovata\n", DISK_DIR); if (d) d.close(); return; }
    File f = d.openNextFile();
    while (f) {
      if (!f.isDirectory()) addName(f.name());
      f.close();
      f = d.openNextFile();
    }
    d.close();
  }
  sortNames();
  g_mounted = -1;                                                       // riallinea l'indice del disco montato
  for (uint8_t i = 0; i < g_count; i++) if (g_mountedName[0] && strcmp(g_names[i], g_mountedName) == 0) g_mounted = i;
  Serial.printf("[DISK] %u file .d64 in %s\n", g_count, DISK_DIR);
}

// ---------------------------------------------------------------------------------------------
// Mount / eject
// ---------------------------------------------------------------------------------------------
static void eject() {
  g_d64.unmount();
  if (g_file) g_file.close();
  g_mounted = -1; g_mountedName[0] = 0;
}

static void postMountMessage(const char* prefix, const char* name) {
  char b[32], base[DISK_NAME_LEN];
  strncpy(base, name, sizeof(base) - 1); base[sizeof(base) - 1] = 0;
  size_t n = strlen(base);
  if (n > 4 && strcasecmp(base + n - 4, ".d64") == 0) base[n - 4] = 0;
  snprintf(b, sizeof(b), "%s%.14s", prefix, base);
  uiPostMessage(b, 3000);
}

bool diskStartGame(const char* path) {
  g_d64.reset();
  if (g_file) g_file.close();
  g_file = loader.openFile(path, "r");
  if (!g_file) { Serial.printf("[DISK] impossibile aprire %s\n", path); return false; }
  if (!g_d64.mount(fileRead, nullptr, g_file.size())) {
    Serial.printf("[DISK] %s: non e' un D64 valido\n", path);
    g_file.close();
    return false;
  }
  cpu.setDiskTraps(true);
  autostartArm();
  Serial.printf("[DISK] avvio di %s\n", path);
  return true;
}

static bool doMount(uint8_t idx) {
  if (idx >= g_count || !ensureFs()) return false;
  eject();
  char path[DISK_NAME_LEN + 24];
  snprintf(path, sizeof(path), "%s/%s", DISK_DIR, g_names[idx]);
  g_file = loader.openFile(path, "r");
  if (!g_file) { Serial.printf("[DISK] impossibile aprire %s\n", path); return false; }
  if (!g_d64.mount(fileRead, nullptr, g_file.size())) {
    Serial.printf("[DISK] %s: dimensione %u non valida per un D64\n", path, (unsigned)g_file.size());
    g_file.close();
    return false;
  }
  g_mounted = idx;
  strncpy(g_mountedName, g_names[idx], sizeof(g_mountedName) - 1); g_mountedName[sizeof(g_mountedName) - 1] = 0;
  Serial.printf("[DISK] montato %s (%u byte)\n", path, (unsigned)g_file.size());
  return true;
}

// ---------------------------------------------------------------------------------------------
// Core0
// ---------------------------------------------------------------------------------------------
void diskSetEnabled(bool en) {
  g_enabled = en;
  g_d64.reset();
  cpu.setDiskTraps(en);                                                 // il flag vale solo in BASIC
  diskMenuEnable(en);
}

void diskService() {
  if (!g_enabled) return;
  uint8_t r = g_req;
  if (r == REQ_NONE) return;
  uint8_t res = 0;
  switch (r) {
    case REQ_LIST:  scanDir(); res = 1; break;
    case REQ_MOUNT: res = doMount(g_arg) ? 1 : 0;
                    if (res) postMountMessage("DISK: ", g_names[g_arg]); else uiPostMessage("DISK MOUNT FAILED", 3000);
                    break;
    case REQ_EJECT: eject(); uiPostMessage("DISK EJECTED", 2000); res = 1; break;
  }
  g_res = res;
  __dmb();
  g_req = REQ_NONE;
}

// ---------------------------------------------------------------------------------------------
// Core1: richieste (bloccanti, ma l'audio continua a essere servito)
// ---------------------------------------------------------------------------------------------
static bool request(uint8_t op, uint8_t arg) {
  g_arg = arg; g_res = 0;
  __dmb();
  g_req = op;
  uint32_t t0 = millis();
  while (g_req != REQ_NONE) {
    uiAudioPoll();
    sleep_us(200);
    if (millis() - t0 > 15000) return false;                             // SD bloccata: non restare appesi
  }
  __dmb();
  return g_res != 0;
}

bool        diskRequestList()          { return request(REQ_LIST, 0); }
uint8_t     diskCount()                { return g_count; }
const char* diskName(uint8_t i)        { return i < g_count ? g_names[i] : ""; }
bool        diskListTruncated()        { return g_truncated; }
int         diskMountedIndex()         { return g_mounted; }
bool        diskRequestMount(uint8_t i){ return request(REQ_MOUNT, i); }
bool        diskRequestEject()         { return request(REQ_EJECT, 0); }

#endif  // DISK_ENABLE
