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
#include "SID_shared.h"
#include "AudioOut.h"
#include "FramePacer.h"
#include "VideoCore.h"
#include "JoystickRouter.h"
#include "SkipKeysUtils.h"
#include "DiskService.h"
#include "DiskAutostart.h"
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
  // Coda delle scritture SID: da qui ogni scrittura porta con se' il suo ciclo emulato
  sidQueueHead = 0;
  sidQueueTail = 0;
  g_cpuExecBase = g_emuCycles;
  __compiler_memory_barrier();
  g_sidQueueOn = true;
#if !SID_ON_CORE1
  audioOut.begin();                                 // IRQ DMA I2S su core0
#endif
  multicore_launch_core1(video_core1_entry);
  uiPostMessage(g_joyPort == 1 ? "JOYSTICK ON PORT 1" : "JOYSTICK ON PORT 2", JOY_MSG_DURATION_MS);
}

void emuLoop() {
  emuStart();
  int lineInFrame = 0;
  // Cicli eseguiti oltre il budget di una riga (<= 0): si scalano dalla successiva. Senza, un frame
  // durava circa 20070 cicli invece di 19656 e gli split pilotati dai timer CIA andavano alla deriva.
  int lineCarry = 0;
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
      // La CPU si ferma al prossimo underflow di un timer CIA che genera un interrupt
      // (NMI della CIA2 o IRQ della CIA1, timer A o B): entrambe le CIA vengono aggiornate
      // dopo ogni pezzo e l'interrupt parte al ciclo giusto.
      int lineLeft = CYCLES_PER_LINE + lineCarry;
      while (lineLeft > 0) {
        int chunk = lineLeft;
        const uint32_t toNmi = cia2.cyclesToNmi();
        if (toNmi < (uint32_t)chunk) {
          chunk = (int)toNmi;
        }
        const uint32_t toIrq = cia1.cyclesToIrq();
        if (toIrq < (uint32_t)chunk) {
          chunk = (int)toIrq;
        }
        g_cpuExecBase = g_emuCycles + cycles;        // ciclo emulato all'inizio di questa chiamata
        const int done = cpu.execCPU(chunk);
        cia2.update(done);
        cia1.update(done);
        cycles += done;
        lineLeft -= done;
      }
      lineCarry = lineLeft;
      vic2.doRasterLine();                           // puo' chiamare onVicFrameEnd()
      if (++lineInFrame >= RASTER_LINES) lineInFrame = 0;
    }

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
      autostartService(cpu);                         // D64 scelto dal menu giochi: LOAD e RUN
#if PROFILE_STATS
      if ((++frames % 250) == 0) {
        uint32_t tot = waitUs + busyUs;
        uint32_t sy = audioOut.stats.synthUs, dsy = sy - lastSynth; lastSynth = sy;
        Serial.printf("[emu] %uHz sid=%u%% load=%u%% slice avg=%uus max=%uus fill=%u skip=%u present=%uus drop=%u guard=%u filler=%u\n",
          (unsigned)SID_SAMPLE_RATE, tot ? (unsigned)(100ULL * dsy / tot) : 0,
          tot ? (unsigned)(100ULL * busyUs / tot) : 0, slices ? busyUs / slices : 0, maxSlice,
          g_audioFill, pacer.skipLevel(), g_presentUs, droppedFrames,
          audioOut.stats.guardTrips, audioOut.stats.fillerSamples);
        Serial.printf("[sid] coda=%u overflow=%u\n",
          (unsigned)((sidQueueHead - sidQueueTail) & (SID_QUEUE_SIZE - 1)), (unsigned)g_sidQueueOverflows);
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
