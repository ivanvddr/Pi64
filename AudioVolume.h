/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
// Volume regolabile dal menu principale, valido per I2S e per PWM.
//
// Il volume e' un livello 0..AUDIO_VOLUME_STEPS (0 = muto). Al livello AUDIO_VOLUME_DEFAULT il guadagno
// e' quello nominale di config_v2.h (I2S_GAIN_Q8 / PWM_GAIN_Q8), quindi con il valore predefinito il
// suono e' identico a prima. Sopra e sotto la curva e' quadratica (piu' naturale per l'orecchio).
// Il livello scelto viene ricordato nell'EEPROM emulata nella flash (settore separato dal LittleFS).
#pragma once
#include <Arduino.h>
#include "configs.h"

// Guadagno Q8 usato da AudioOut::pumpSid() (256 = 1.0). Scritto solo dal menu, prima che parta il core1.
extern volatile int32_t g_audioGainQ8;

void    audioVolumeInit();            // legge l'EEPROM (o usa il predefinito) e calcola il guadagno
uint8_t audioVolumeLevel();
void    audioVolumeSet(uint8_t level);   // 0..AUDIO_VOLUME_STEPS; non scrive in flash
bool    audioVolumeSave();            // scrive in flash solo se il livello e' cambiato
