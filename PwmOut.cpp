/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
#include "PwmOut.h"

#if AUDIO_OUTPUT == AUDIO_OUT_PWM
#include "hot.h"
#include "hardware/pwm.h"
#include "hardware/dma.h"
#include "hardware/clocks.h"

#define PWM_LEVELS      (1u << PWM_AUDIO_BITS)
#define PWM_MID         (PWM_LEVELS / 2)
#define PWM_DROP_BITS   (16 - PWM_AUDIO_BITS)

// Il timer DMA lavora a clk_sys * num / den (16 bit ciascuno): cerca la frazione migliore
static void pacerFraction(uint32_t rate, uint16_t& num, uint16_t& den) {
  const uint64_t sys = clock_get_hz(clk_sys);
  uint64_t bestErr = 0, bestDen = 0;
  for (uint32_t n = 1; n <= 64; n++) {
    uint64_t d = (sys * n + rate / 2) / rate;
    if (d > 0xFFFF) break;
    uint64_t a = sys * n, b = (uint64_t)rate * d;
    uint64_t err = a > b ? a - b : b - a;              // errore = err / d
    if (!bestDen || err * bestDen < bestErr * d) { bestErr = err; bestDen = d; num = n; den = d; }
  }
}

bool PwmOut::setBuffers(size_t buffers, size_t words) {
  if (_arb) return false;
  _buffers = buffers;
  _words = words;
  return true;
}

bool PwmOut::begin(uint32_t sampleRate) {
  if (_arb) return false;

  // Portante: clk_sys / 2^PWM_AUDIO_BITS (146 kHz a 300 MHz con 11 bit)
  const uint slice = pwm_gpio_to_slice_num(PWM_AUDIO_PIN);
  pwm_config cfg = pwm_get_default_config();
  pwm_config_set_wrap(&cfg, PWM_LEVELS - 1);
  pwm_init(slice, &cfg, false);
  pwm_set_both_levels(slice, PWM_MID, PWM_MID);
  gpio_set_function(PWM_AUDIO_PIN, GPIO_FUNC_PWM);
  pwm_set_enabled(slice, true);

  int timer = dma_claim_unused_timer(false);
  if (timer < 0) return false;
  uint16_t num = 0, den = 0;
  pacerFraction(sampleRate, num, den);
  if (!den) { dma_timer_unclaim(timer); return false; }
  dma_timer_set_fraction(timer, num, den);

  // Ogni parola a 32 bit scrive i due canali della slice (stesso valore).
  // Il "silenzio" in caso di underrun e' il livello centrale.
  const uint32_t silence = PWM_MID | (PWM_MID << 16);
  _arb = new AudioBufferManager(_buffers, _words, silence, OUTPUT, DMA_SIZE_32);
  if (!_arb->begin(dma_get_timer_dreq(timer), (volatile void*)&pwm_hw->slice[slice].cc)) {
    delete _arb;
    _arb = nullptr;
    dma_timer_unclaim(timer);
    return false;
  }
  return true;
}

HOT int PwmOut::availableForWrite() {
  return _arb ? _arb->available() * 4 : 0;   // 1 parola = 1 campione
}

HOT size_t PwmOut::write(const uint8_t* buffer, size_t size) {
  if (!_arb) return 0;
  const int16_t* in = (const int16_t*)buffer;
  size_t frames = size / 4, done = 0;
  uint32_t words[32];
  while (done < frames) {
    size_t n = frames - done;
    if (n > 32) n = 32;
    for (size_t i = 0; i < n; i++) {
      _rnd ^= _rnd << 13; _rnd ^= _rnd >> 17; _rnd ^= _rnd << 5;
      // signed -> unsigned, piu' 1 LSB di dither, poi riduzione a PWM_AUDIO_BITS
      int32_t u = (int32_t)in[2 * (done + i)] + 32768 + (int32_t)(_rnd & ((1u << PWM_DROP_BITS) - 1));
      if (u > 65535) u = 65535;
      uint32_t level = (uint32_t)u >> PWM_DROP_BITS;
      words[i] = level | (level << 16);
    }
    size_t w = _arb->write(words, n, false);
    done += w;
    if (w < n) break;                        // ring pieno
  }
  return done * 4;
}
#endif
