/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
#include "AudioOut.h"
#include "AudioVolume.h"
#include "pico/stdlib.h"

AudioOut audioOut;
volatile uint32_t g_emuCycles = 0;
volatile uint32_t g_audioFill = 0;

bool AudioOut::begin() {
#if AUDIO_OUTPUT == AUDIO_OUT_I2S
  _out.setBCLK(I2S_BCLK_PIN);          // LRCLK = BCLK+1
  _out.setDATA(I2S_DIN_PIN);
  _out.setBitsPerSample(16);
#endif
  _out.setBuffers(I2S_NUM_BUFFERS, I2S_WORDS_PER_BUFFER);
  if (!_out.begin(SID_SAMPLE_RATE)) {
    Serial.println(AUDIO_OUT_NAME " begin FAILED");
    return false;
  }
  _lastCycles = g_emuCycles;
  _posCycles = _lastCycles;
  _posFrac = 0;
  Serial.printf(AUDIO_OUT_NAME " ok: %d Hz, ring %d frames\n", SID_SAMPLE_RATE, I2S_RING_FRAMES);
  return true;
}

HOT uint32_t AudioOut::fillFrames() {
  // availableForWrite() = byte liberi (stereo 16/16 => 4 byte per frame)
  int freeFrames = _out.availableForWrite() >> 2;
  int fill = (int)I2S_RING_FRAMES - freeFrames;
  return fill < 0 ? 0 : (uint32_t)fill;
}

HOT void AudioOut::pumpSid(SID& sid, uint32_t n, bool filler) {
  int16_t st[64];                       // 32 frame stereo per giro
  // Allinea l'orologio del SID al ciclo emulato del primo campione di questo blocco
  sid.setTimelineFrozen(filler);
  if (!filler) {
    sid.alignClock(_posCycles);
    const uint32_t num = n * (uint32_t)C64_CLOCK_HZ + _posFrac;   // n <= 64: nessun overflow
    _posCycles += num / SID_SAMPLE_RATE;
    _posFrac = num % SID_SAMPLE_RATE;
  }
  while (n) {
    uint32_t freeFrames = (uint32_t)(_out.availableForWrite() >> 2);
    uint32_t chunk = n > 32 ? 32 : n;
    if (freeFrames < chunk) {           // ring pieno: non bloccare mai
      stats.dropped += n;
      return;
    }
    uint32_t tSynth = time_us_32();
    const int32_t gain = g_audioGainQ8;                  // volume scelto nel menu
    for (uint32_t i = 0; i < chunk; i++) {
      int32_t s = ((int32_t)sid.audioTick() * gain) >> 8;
      if (s > 32767) s = 32767; else if (s < -32768) s = -32768;
      st[2 * i] = st[2 * i + 1] = (int16_t)s;
    }
    stats.synthUs += time_us_32() - tSynth;
    _out.write((const uint8_t*)st, chunk * 4);
    n -= chunk;
  }
}

// cicli emulati -> campioni da produrre (accumulatore a resto: nessuna deriva)
HOT uint32_t AudioOut::samplesForCycles(uint32_t cycles) {
  _acc += (uint64_t)cycles * SID_SAMPLE_RATE;
  uint32_t n = (uint32_t)(_acc / C64_CLOCK_HZ);
  _acc -= (uint64_t)n * C64_CLOCK_HZ;
  return n;
}

// Master clock = DMA audio (clock dal quarzo). Chiamata spesso (<= ~100 us) da chi possiede l'audio.
HOT void AudioOut::service(SID& sid) {
  uint32_t fill = fillFrames();

  // 1) campioni dovuti al tempo emulato trascorso (audio in sincro con l'emulazione)
  uint32_t cyc = g_emuCycles;
  uint32_t d = cyc - _lastCycles;
  _lastCycles = cyc;
  if (d) _pending += samplesForCycles(d);

  // 2) GUARDRAIL: ring quasi vuoto -> l'audio ha la precedenza assoluta. Il SID gira "a vuoto"
  //    (registri congelati, inviluppi e fasi proseguono) fino a LOW. L'emulazione non recupera
  //    a raffica: rallenta, ma suono pulito e intonazione corretta.
  if (fill < AUDIO_CRIT_FRAMES) {
    uint32_t need = AUDIO_LOW_FRAMES - fill;
    pumpSid(sid, need, true);
    stats.fillerSamples += need;
    stats.guardTrips++;
    fill += need;
  }

  // 3) produzione regolare (a blocchi, per non bloccare chi chiama troppo a lungo)
  if (_pending) {
    uint32_t room = fill < I2S_RING_FRAMES ? (uint32_t)I2S_RING_FRAMES - fill : 0;
    uint32_t n = _pending;
    if (n > room) n = room;
    if (n > 64) n = 64;
    if (n) { pumpSid(sid, n); _pending -= n; fill += n; }
  }
  g_audioFill = fill;
}

void AudioOut::freeRun(SID& sid) {
  for (;;) {
    uint32_t fill = fillFrames();
    if (fill < AUDIO_TARGET_FRAMES) pumpSid(sid, 32);
    else sleep_us(200);
  }
}
