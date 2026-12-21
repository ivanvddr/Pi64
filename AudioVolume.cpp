/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
#include "AudioVolume.h"
#include <EEPROM.h>

volatile int32_t g_audioGainQ8 = AUDIO_GAIN_Q8;

static uint8_t g_level = AUDIO_VOLUME_DEFAULT;
static int16_t g_savedLevel = -1;                 // livello presente in flash (-1 = sconosciuto)

#define EE_SIZE   256
#define EE_MAGIC0 0x50                            // 'P'
#define EE_MAGIC1 0x36                            // '6'

static int32_t gainForLevel(uint8_t l) {
  const int32_t d2 = (int32_t)AUDIO_VOLUME_DEFAULT * AUDIO_VOLUME_DEFAULT;
  return ((int32_t)AUDIO_GAIN_Q8 * l * l + d2 / 2) / d2;          // nominale * (l/default)^2
}

void audioVolumeSet(uint8_t level) {
  if (level > AUDIO_VOLUME_STEPS) level = AUDIO_VOLUME_STEPS;
  g_level = level;
  g_audioGainQ8 = gainForLevel(level);
}

uint8_t audioVolumeLevel() { return g_level; }

void audioVolumeInit() {
  uint8_t level = AUDIO_VOLUME_DEFAULT;
  EEPROM.begin(EE_SIZE);
  if (EEPROM.read(0) == EE_MAGIC0 && EEPROM.read(1) == EE_MAGIC1) {
    uint8_t l = EEPROM.read(2), chk = EEPROM.read(3);
    if ((uint8_t)(l ^ 0xA5) == chk && l <= AUDIO_VOLUME_STEPS) { level = l; g_savedLevel = l; }
  }
  EEPROM.end();
  audioVolumeSet(level);
  Serial.printf("Volume: level %u/%u (gain %d/256)\n", g_level, AUDIO_VOLUME_STEPS, (int)g_audioGainQ8);
}

// Scrivere in flash ferma le letture XIP: va fatto solo nel menu, quando il core1 non e' ancora partito.
bool audioVolumeSave() {
  if (g_savedLevel == g_level) return true;
  EEPROM.begin(EE_SIZE);
  EEPROM.write(0, EE_MAGIC0);
  EEPROM.write(1, EE_MAGIC1);
  EEPROM.write(2, g_level);
  EEPROM.write(3, (uint8_t)(g_level ^ 0xA5));
  bool ok = EEPROM.end();
  if (ok) g_savedLevel = g_level;
  Serial.printf("Volume saved: %u (%s)\n", g_level, ok ? "ok" : "ERROR");
  return ok;
}
