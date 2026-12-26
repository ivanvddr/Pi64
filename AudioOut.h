/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
#pragma once
#include <Arduino.h>
#include "configs.h"
#if AUDIO_OUTPUT == AUDIO_OUT_PWM
#include "PwmOut.h"
#else
#include <I2S.h>
#endif
#include "SID.h"

struct AudioStats {
  volatile uint32_t fillerSamples = 0;   // campioni generati senza avanzare la CPU (guardrail)
  volatile uint32_t guardTrips    = 0;   // quante volte e' scattato il guardrail
  volatile uint32_t dropped       = 0;   // campioni scartati (ring pieno: non dovrebbe succedere)
  volatile uint32_t synthUs       = 0;   // microsecondi spesi a sintetizzare (per il carico del SID)
};

// Cicli C64 emulati (scrive core0, legge chi sintetizza). Wrap a 32 bit gestito con la differenza.
extern volatile uint32_t g_emuCycles;
// Frame audio in coda (scrive chi possiede l'uscita audio, legge core0 per il pacing).
extern volatile uint32_t g_audioFill;

class AudioOut {
public:
  // Va chiamata sul core che chiamera' service()/freeRun(): l'IRQ DMA dell'audio gira su quel core.
  bool begin();
  HOT uint32_t fillFrames();
  // filler = campioni di riempimento senza tempo emulato (guardrail): l'orologio del SID non avanza
  HOT void pumpSid(SID& sid, uint32_t n, bool filler = false);
  // Produce audio in proporzione ai cicli emulati + guardrail anti-underrun. Aggiorna g_audioFill.
  HOT void service(SID& sid);
  // SID player: produce solo in base al riempimento del ring (non ritorna)
  void freeRun(SID& sid);
  AudioStats stats;
private:
  HOT uint32_t samplesForCycles(uint32_t cycles);
#if AUDIO_OUTPUT == AUDIO_OUT_PWM
  PwmOut _out;
#else
  I2S _out{OUTPUT};
#endif
  uint64_t _acc = 0;
  uint32_t _lastCycles = 0;
  uint32_t _pending = 0;
  // Ciclo emulato a cui corrisponde il prossimo campione regolare (per la coda di scritture SID)
  uint32_t _posCycles = 0;
  uint32_t _posFrac = 0;      // resto in unita' di 1/SID_SAMPLE_RATE di ciclo
};
extern AudioOut audioOut;
