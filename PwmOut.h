/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
// Uscita audio PWM + DMA (filtro RC -> PAM8403).
// Espone gli stessi metodi di I2S usati da AudioOut, cosi' pacing audio-locked,
// guardrail e SID player funzionano senza differenze tra le due uscite.
#pragma once
#include <Arduino.h>
#include "configs.h"

#if AUDIO_OUTPUT == AUDIO_OUT_PWM
#include <AudioBufferManager.h>

class PwmOut {
public:
  bool setBuffers(size_t buffers, size_t words);
  bool begin(uint32_t sampleRate);
  // Byte liberi, contati come l'I2S stereo 16 bit: 4 byte per frame
  int availableForWrite();
  // Frame stereo int16 (si usa il canale sinistro). Non blocca mai.
  size_t write(const uint8_t* buffer, size_t size);
private:
  AudioBufferManager* _arb = nullptr;
  size_t _buffers = 8;
  size_t _words = 32;
  uint32_t _rnd = 0x12345678;    // dither
};
#endif
