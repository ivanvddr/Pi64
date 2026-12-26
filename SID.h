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
#ifndef SID_H
#define SID_H

#include "configs.h"
#include "hot.h"
#include <stdint.h>
#include "SID_shared.h"
#include <Arduino.h>

// PolyBLEP: riduce l'aliasing di dente di sega, pulse e hard sync (1 = attivo).
// Costo: pochi confronti per voce per campione + ~20 operazioni per ogni fronte.
#ifndef SID_POLYBLEP
#define SID_POLYBLEP 1
#endif

// Offset DC del mixer (come sul 6581): il registro volume $D418 lo moltiplica, cosi' i
// campioni digitalizzati suonati scrivendo il volume diventano udibili. 0 = disattivato.
// Escursione massima di un digi = SID_DIGI_DC * 15/16. Sul 6581 l'offset DC delle tre voci
// rende i digi forti circa quanto una voce piena (escursione ~16000 dopo il mix): 16384 la
// riproduce. Abbassare (es. 8192) se le voci digitalizzate risultano troppo forti.
#ifndef SID_DIGI_DC
#define SID_DIGI_DC 16384
#endif

// Oltre questo anticipo (cicli) una scrittura in coda non e' plausibile: si riallinea l'orologio
#define SID_QUEUE_MAX_LEAD 200000


// Stati dell'inviluppo (come nel chip: decay e sustain sono un unico stato)
enum : uint8_t {
    ENV_ATTACK = 0,
    ENV_DECAY_SUSTAIN = 1,
    ENV_RELEASE = 3
};

struct Voice {
    uint32_t phase;          // accumulatore a 24 bit (bit 0..23)
    uint32_t inc;            // incremento per campione, in unita' dell'accumulatore
    uint16_t freqReg;
    uint16_t pwReg;
    uint8_t ctrl;
    uint8_t ad;
    uint8_t sr;
    uint16_t env;            // contatore d'inviluppo a 8 bit (0..255), come nel chip
    uint8_t envState;
    uint16_t rate_counter;   // contatore di rate a 15 bit, in cicli C64
    uint8_t expCounter;      // contatore esponenziale (decay/release)
    uint8_t expPeriod;       // 1, 2, 4, 8, 16, 30 secondo il livello
    bool holdZero;           // inviluppo fermo a 0 fino al prossimo attack
    bool msbRise;            // il bit 23 dell'accumulatore e' salito in questo campione
    mutable uint32_t lfsr;   // registro del noise a 23 bit
    // PolyBLEP
    int32_t  blepHeld;       // campione precedente (uscita DAC), corretto prima di uscire
    uint32_t blepRecip;      // reciproco di (inc >> blepShift), Q28: frazioni senza divisioni
    uint8_t  blepShift;
};

struct FilterState {
    int32_t vlp;
    int32_t vbp;
    int32_t hp;
};

class SID {
public:
    // gestione qualita
    enum QualityMode {
        QUALITY_FULL,     // massima fedelta (SID Player)
        QUALITY_BALANCED, // filtro semplificato + sync ridotto
        QUALITY_FAST      // no anti-aliasing + filtro minimo
    };
    
    SID();
    
    void reset();
    void begin(uint32_t fs = SID_SAMPLE_RATE);
    
    // Coda delle scritture: AudioOut dice a quale ciclo emulato corrisponde il prossimo
    // campione (alignClock) e se i campioni sono di riempimento senza tempo emulato (frozen).
    inline void alignClock(uint32_t cycle) { sidClock = cycle; }
    inline void setTimelineFrozen(bool frozen) { timelineFrozen = frozen; }
    void initPWM(uint8_t audio_pin);
    
    // cambia modalita a runtime
    void setQualityMode(QualityMode mode);
    QualityMode getQualityMode() const { return currentQuality; }
    
    // genera campione audio
    int16_t audioTick();
    
    inline uint16_t getVoiceEnvelope(int i) const { return v[i].env; }
    inline uint32_t getVoicePhase(int i) const { return v[i].phase; }
    inline uint32_t getVoiceLFSR(int i) const { return v[i].lfsr; }
    
private:
    // modalita corrente
    QualityMode currentQuality;
    
    // contatori per sync adattivo
    uint8_t syncInterval;  // 22 per FULL, 44 per BALANCED/FAST
    
    // voci
    Voice v[3];
    
    // filtro
    FilterState filter;
    uint8_t fcLo, fcHi;
    uint8_t resFilt;
    uint8_t modeVol;
    uint16_t filter_w;
    
    //sSample rate e timing
    uint32_t sampleRate;
    uint32_t PHASE_K;
    
    // modulazione PWM
    uint slice_num;
    
    // Cicli C64 per campione in virgola fissa Q16 (~44.68 a 22050 Hz) e resto accumulato
    uint32_t cyclesPerSampleQ16;
    uint32_t cycleAccQ16;
    uint32_t sampleCycles;      // cicli C64 del campione corrente (44 o 45)
    
    // Coda delle scritture
    uint32_t sidClock;          // ciclo emulato all'inizio del campione corrente
    bool     timelineFrozen;    // campioni di riempimento: l'orologio non avanza
    uint8_t  syncCounter;       // percorso classico (SID player): lettura ogni syncInterval campioni
    
    // Uscita: passa-alto ~16 Hz (condensatore d'uscita del C64), toglie DC e offset dei digi
    int32_t  dcX1, dcY1;
    int32_t  dcR;               // coefficiente Q15
    int32_t  dacSwing;          // dacLut[4095] - dacLut[0]: ampiezza di un salto completo
    int16_t  dacLut[4096];      // v3: DAC gia' scalato a int16 (8 KB in RAM, 16 KB di tabella in flash non letta piu')
    
    // Anti-aliasing
    int16_t aa_x1, aa_x2, aa_y1, aa_y2;
    uint32_t dither_lfsr;
    
    // Tabelle statiche
    static const uint16_t RATE_PERIODS[16];
    static const uint32_t DAC_TABLE[4096];
    
    // Metodi core (comuni)
    void recalcPhaseInc(int i);
    void updateFilterCoeff();
    void syncFromSharedRegs();
    void writeReg(uint8_t reg, uint8_t value);   // applica subito una scrittura a un registro
    void serviceRegisterWrites();                // prima di ogni campione: coda o percorso classico
    int32_t outputStage(int32_t mix, uint8_t vol); // offset DC, volume, passa-alto
    
    // audioTick 
    int16_t audioTick_Full();      // Massima qualita
    int16_t audioTick_Balanced();  // Filtro semplificato
    int16_t audioTick_Fast();      // Minimo overhead
    
    // generazioni forme onda (comune a tutte le modalita)
    inline uint16_t triWave(int i) const;              // con ring modulation
    inline uint16_t sawWave(uint32_t ph) const;
    inline uint16_t pulseWave(uint32_t ph, uint16_t pw, uint8_t ctrl) const;
    inline uint16_t noiseWave(const Voice& vv) const;  // uscita del registro (mantenuta tra i clock)
    uint16_t voiceWave(int i) const;                    // forma d'onda selezionata (anche combinata)
    
    // DAC
    inline int16_t waveToDac(uint16_t wave) const;
    
    // Voice rendering (comune): oscillatori, sync, noise, inviluppi, OSC3/ENV3
    void renderVoices(int16_t out[3]);
    
    // PolyBLEP: frazione di campione trascorsa da un fronte (Q16) e livello DAC del dente/pulse
    inline uint32_t blepFraction(const Voice& vv, uint32_t excess) const;
    inline int32_t blepLevel(const Voice& vv, uint32_t pos) const;
    
    // ADSR (fedele al chip: rate counter a 15 bit, contatore esponenziale)
    void updateADSR(int i, uint32_t cycles);
    
    // filtri - 3 versioni
    int16_t applyMultiFilter_Full(int32_t sum);      // 64-bit math
    int16_t applyMultiFilter_Balanced(int32_t sum);  // 32-bit math
    int16_t applyFilter_Fast(int32_t sum);           // Single-pass LP
    
    // anti-aliasing (solo FULL)
    inline int16_t applyAntiAliasing(int16_t input);
};

#endif // SID_H