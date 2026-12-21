/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 * Puoi ridistribuirlo e/o modificarlo secondo i termini della GPLv3.
 *
 * Questo programma è distribuito nella speranza che sia utile,
 * ma SENZA ALCUNA GARANZIA; senza neppure la garanzia implicita
 * di COMMERCIABILITÀ o IDONEITÀ PER UN PARTICOLARE SCOPO.
 * Vedi la licenza GPLv3 per maggiori dettagli.
 */
// Core0: solo emulazione (CPU + CIA + VIC). Audio e video su core1 (SID_ON_CORE1=1).
#include <Arduino.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "configs.h"
#include "cpu.h"
#include "vic2.h"
#include "CIA1.h"
#include "CIA2.h"
#include "SID.h"
#include "AudioOut.h"
#include "FramePacer.h"
#include "VideoCore.h"
#include "JoystickRouter.h"
#include "SkipKeysUtils.h"
#include "DiskService.h"
#include "EmuCore.h"
#include "PS2Keyboard.h"

extern cpu  cpu;
extern vic2 vic2;
extern CIA1 cia1;
extern CIA2 cia2;
extern SID  sid;
extern PS2Keyboard keyboard;

static FramePacer pacer;
static bool curPublish = true;
static volatile bool frameFlag = false;
static uint32_t droppedFrames = 0;

// Chiamata da vic2::doRasterLine() quando l'ultima riga visibile del frame e' completa (core0)
HOT void onVicFrameEnd() {
  if (curPublish && !vic2.publishFrame()) droppedFrames++;
  curPublish = pacer.onFrameBoundary(g_audioFill, g_presentUs);
#if FRAMESKIP_SKIP_PIXELS
  vic2.skipPixels = !curPublish;
#endif
  frameFlag = true;
}

// Da C64setup(initAll): stato SID pulito
void emuPrepare() {
  sid.reset();
  sid.begin(SID_SAMPLE_RATE);                       // niente PWM: l'uscita e' I2S
}

// Primo passo di emuLoop(), dopo il caricamento del gioco. Da qui SOLO core1 tocca il TFT.
static void emuStart() {
#if !SID_ON_CORE1
  audioOut.begin();                                 // IRQ DMA I2S su core0
#endif
  multicore_launch_core1(video_core1_entry);
  uiPostMessage(g_joyPort == 1 ? "JOYSTICK ON PORT 1" : "JOYSTICK ON PORT 2", JOY_MSG_DURATION_MS);
}

void emuLoop() {
  emuStart();
  int lineInFrame = 0;
  uint32_t frames = 0;
#if PROFILE_STATS
  uint32_t waitUs = 0, busyUs = 0, maxSlice = 0, slices = 0, lastSynth = 0;
#endif
  for (;;) {
#if PROFILE_STATS
    uint32_t t0 = time_us_32();
#endif
    // 1) pacing: se siamo in ANTICIPO sul DMA I2S aspettiamo (timing reale > framerate)
    while (g_audioFill > AUDIO_TARGET_FRAMES) {
#if !SID_ON_CORE1
      audioOut.service(sid);
#endif
      sleep_us(50);
    }
#if PROFILE_STATS
    uint32_t t1 = time_us_32();
#endif
    // 2) una slice = 8 raster line (~504 cicli, ~0.5 ms di tempo C64)
    uint32_t cycles = 0;
    for (int i = 0; i < LINES_PER_CALLBACK; i++) {
      cycles += cpu.execCPU(CYCLES_PER_LINE);
      vic2.doRasterLine();                           // puo' chiamare onVicFrameEnd()
      if (++lineInFrame >= RASTER_LINES) lineInFrame = 0;
    }
    cia1.update(cycles);
    cia2.update(cycles);

    // 3) pubblica il tempo emulato: l'audio produce campioni in proporzione
    g_emuCycles += cycles;
#if !SID_ON_CORE1
    audioOut.service(sid);
#endif

    // 4) servizi a bassa frequenza
    // Tastiera PS/2: stesso core e stesso thread che legge la CIA1 (niente corse), ~2000 volte
    // al secondo. La base tempi sono i cicli emulati (~1 us): la durata minima di pressione
    // e' garantita in tempo C64 anche se l'emulazione rallenta.
    keyboard.processKeys(16, g_emuCycles);
    joyPortService();
    diskService();                                   // BASIC: mount/eject D64 richiesti dal menu (core1)
#if PROFILE_STATS
    uint32_t t2 = time_us_32();
    waitUs += t1 - t0; busyUs += t2 - t1; slices++;
    if (t2 - t1 > maxSlice) maxSlice = t2 - t1;
#endif
    if (frameFlag) {
      frameFlag = false;
      updateSkipSequence();
#if PROFILE_STATS
      if ((++frames % 250) == 0) {
        uint32_t tot = waitUs + busyUs;
        uint32_t sy = audioOut.stats.synthUs, dsy = sy - lastSynth; lastSynth = sy;
        Serial.printf("[emu] %uHz sid=%u%% load=%u%% slice avg=%uus max=%uus fill=%u skip=%u present=%uus drop=%u guard=%u filler=%u\n",
          (unsigned)SID_SAMPLE_RATE, tot ? (unsigned)(100ULL * dsy / tot) : 0,
          tot ? (unsigned)(100ULL * busyUs / tot) : 0, slices ? busyUs / slices : 0, maxSlice,
          g_audioFill, pacer.skipLevel(), g_presentUs, droppedFrames,
          audioOut.stats.guardTrips, audioOut.stats.fillerSamples);
        Serial.printf("[kbd] edge=%u byte=%u err=%u glitch=%u ovf=%u coda=%u persi=%u\n",
          (unsigned)PS2Keyboard::isrCallCount, (unsigned)PS2Keyboard::scancodeCount,
          (unsigned)PS2Keyboard::frameErrors(), (unsigned)PS2Keyboard::glitches(),
          (unsigned)PS2Keyboard::overflows(), (unsigned)PS2Keyboard::pendingEvents(),
          (unsigned)PS2Keyboard::droppedEvents());
        waitUs = busyUs = maxSlice = slices = 0;
      }
#endif
    }
  }
}
