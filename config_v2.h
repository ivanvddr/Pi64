// ============================================================
// Pi64 v3 - costanti (incluso in fondo a configs.h)
// ============================================================
#pragma once
#include "hot.h"

// ---- Joystick singolo + switch porta ----
#define JOY_PORT_SWITCH_PIN      22      // GP5 (ex JOY2_RIGHT), pulsante verso GND
#define JOY_PORT_DEFAULT         2      // la maggior parte dei giochi usa la porta 2
#define JOY_PORT_SWITCH_DEBOUNCE_MS 300
#define JOY_MSG_DURATION_MS      3000

// ---- Uscita audio: scegline una ----
#define AUDIO_OUT_I2S            1      // DAC/amplificatore I2S (MAX98357A)
#define AUDIO_OUT_PWM            2      // PWM + filtro RC -> PAM8403
#ifndef AUDIO_OUTPUT
#define AUDIO_OUTPUT             AUDIO_OUT_I2S     // <-- cambia qui
#endif
#if AUDIO_OUTPUT != AUDIO_OUT_I2S && AUDIO_OUTPUT != AUDIO_OUT_PWM
#error "AUDIO_OUTPUT deve essere AUDIO_OUT_I2S o AUDIO_OUT_PWM"
#endif

// ---- Audio PWM (PAM8403) ----
#define PWM_AUDIO_PIN            26     // GP26 (in PWM i pin I2S 26/27/28 non sono usati)
#define PWM_AUDIO_BITS           11     // risoluzione; portante = clock Pico / 2^bit
#define PWM_GAIN_Q8              77     // 256 = piena escursione; 77 = 0.3 come la vecchia versione

// ---- Audio I2S (MAX98357A) ----
#define I2S_DIN_PIN              28      
#define I2S_BCLK_PIN             26     
// Tutte le soglie audio sono in millisecondi e si convertono in frame in base a SID_SAMPLE_RATE:
// cambiando la frequenza di campionamento (22050 / 31250 / 44100) nulla va ritoccato.
#define MS_TO_FRAMES(ms)         ((uint32_t)(ms) * (uint32_t)SID_SAMPLE_RATE / 1000u)                                        // LRCLK = BCLK+1 = GP4 (ex JOY2_LEFT), imposto dalla libreria																					 
#define I2S_WORDS_PER_BUFFER     32
#define I2S_NUM_BUFFERS          ((MS_TO_FRAMES(46) + I2S_WORDS_PER_BUFFER - 1) / I2S_WORDS_PER_BUFFER)   // ring ~46 ms
#define I2S_RING_FRAMES          (I2S_NUM_BUFFERS * I2S_WORDS_PER_BUFFER)
#define I2S_GAIN_Q8              90     // 256 = guadagno 1.0 (il MAX98357A e' rumoroso: parti basso)
// Buffer, ring e soglie qui sopra/sotto (anche quelli chiamati I2S_*) valgono per entrambe le uscite.
// Volume regolabile dal menu principale (VOLUME, joystick sinistra/destra): livelli 0..STEPS, 0 = muto.
// Al livello AUDIO_VOLUME_DEFAULT il guadagno e' quello nominale (I2S_GAIN_Q8 / PWM_GAIN_Q8).
#define AUDIO_VOLUME_STEPS       10
#define AUDIO_VOLUME_DEFAULT     7
#if AUDIO_OUTPUT == AUDIO_OUT_PWM
#define AUDIO_GAIN_Q8            PWM_GAIN_Q8
#define AUDIO_OUT_NAME           "PWM"
#else
#define AUDIO_GAIN_Q8            I2S_GAIN_Q8
#define AUDIO_OUT_NAME           "I2S"
#endif

// ---- Chi sintetizza il SID ----
// 1 = core1 (consigliato: core0 resta libero per CPU/VIC). L'audio resta agganciato al
//     tempo emulato: core1 produce campioni in proporzione ai cicli C64 eseguiti da core0.
// 0 = core0 (v2): piu' semplice, ma sottrae tempo all'emulazione.
#ifndef SID_ON_CORE1
#define SID_ON_CORE1             1
#endif

// ---- Pacing audio-locked (frame, @SID_SAMPLE_RATE) ----
#define AUDIO_TARGET_FRAMES      MS_TO_FRAMES(20)   // livello a cui l'emulatore "dorme"
#define AUDIO_LOW_FRAMES         MS_TO_FRAMES(10)
#define AUDIO_CRIT_FRAMES        MS_TO_FRAMES(4)    // sotto = guardrail audio-first

// ---- Frame skip (in frame saltati tra due frame presentati) ----
#define FRAMESKIP_MIN            0      // 0 = fino a 50 fps; 1 = max 25 fps ...
#define FRAMESKIP_MAX            4      // mai piu' di 4 saltati di fila (>= 10 fps)
#ifndef FRAMESKIP_SKIP_PIXELS
#define FRAMESKIP_SKIP_PIXELS    0      // 1 = nei frame saltati senza sprite core0 non disegna i pixel
#endif

// Auto-ACK dell'IRQ raster, in raster line EMULATE. Sull'hardware vero l'IRQ resta attivo finche' il
// gioco non lo conferma scrivendo $D019; l'auto-ACK serve solo da valvola di sicurezza contro programmi
// che non confermano mai. Una finestra corta (la v3 iniziale usava 2 linee) PERDE gli IRQ quando un handler
// lungo (>~130 cicli) e' ancora in esecuzione (I=1) mentre scatta il successivo: glitch nei raster split.
// Default: un frame intero. Per il comportamento "legacy" metti 2 o 3.
#ifndef VIC_IRQ_AUTOACK_LINES
#define VIC_IRQ_AUTOACK_LINES    RASTER_LINES
#endif

#define FRAME_US                 20000  // durata frame PAL (approx) per i calcoli del pacer
#define VIDEO_STRIP_H            10     // righe per strip di conversione/DMA (200 = 10 strip)

#define PROFILE_STATS            0      // statistiche sul seriale ogni 250 frame

// ---- Dischi D64 (solo modalita' BASIC) ----
// In BASIC premi FIRE + SKIP insieme: si apre un menu con i file .d64 di DISK_DIR. Scelto il disco,
// LOAD"$",8 / LOAD"NOME",8 / LOAD"NOME",8,1 / RUN funzionano come con un 1541 (in sola lettura).
#ifndef DISK_ENABLE
#define DISK_ENABLE              1      // 0 = niente menu dischi ne servizio SD (il drive virtuale resta inattivo)
#endif
#define DISK_DEVICE              8      // numero di device del drive virtuale
#define DISK_DIR                 "/Pi64/disk"
#define DISK_MAX_FILES           32     // file elencati nel menu
#define DISK_NAME_LEN            48     // lunghezza massima del nome file (compreso .d64)
