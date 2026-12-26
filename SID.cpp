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
#include "SID.h"
#include "hardware/pwm.h"
#include "hardware/clocks.h"

// Voce sorgente di sync e ring modulation: 0 <- 2, 1 <- 0, 2 <- 1
static const uint8_t SYNC_SRC[3] = {2, 0, 1};

// rate periods (invariati)
const uint16_t SID::RATE_PERIODS[16] = {
    9, 32, 63, 95, 149, 220, 267, 313,
    392, 977, 1954, 3126, 3907, 11720, 19532, 31251
};

// costruttore
SID::SID() { 
    currentQuality = QUALITY_FULL;  // default: massima qualita
    syncInterval = 22;
    reset(); 
}

void SID::reset() {
    for (int i = 0; i < 3; ++i) {
        v[i] = Voice();
        v[i].lfsr = 0x7FFFF8;          // valore di reset del registro noise (reSID)
        v[i].envState = ENV_RELEASE;
        v[i].holdZero = true;
        v[i].expPeriod = 1;
    }
    cycleAccQ16 = 0;
    sampleCycles = 44;
    sidClock = 0;
    timelineFrozen = false;
    syncCounter = 0;
    dcX1 = dcY1 = 0;
    dcR = 32619;
    
    filter = FilterState();
    fcLo = fcHi = resFilt = modeVol = 0;
    sampleRate = SID_SAMPLE_RATE;
    PHASE_K = 0;
    filter_w = 0;
    slice_num = 0;
    
    aa_x1 = aa_x2 = aa_y1 = aa_y2 = 0;
    dither_lfsr = 0x12345678;
}

void SID::begin(uint32_t fs) {
    sampleRate = fs ? fs : SID_SAMPLE_RATE;
    PHASE_K = ((uint64_t)C64_CLOCK_HZ << 16) / (uint64_t)sampleRate;
    
    // Cicli C64 per campione (Q16): l'inviluppo avanza in cicli veri, come nel chip
    cyclesPerSampleQ16 = (uint32_t)(((uint64_t)C64_CLOCK_HZ << 16) / sampleRate);
    cycleAccQ16 = 0;
    // Passa-alto a ~16 Hz: R = 1 - 2*pi*16/fs, in Q15 (2*pi*32768 = 205887)
    dcR = 32768 - (int32_t)((205887u * 16u + sampleRate / 2) / sampleRate);
    dcX1 = dcY1 = 0;
    
    for (int i = 0; i < 4096; ++i) {
        int32_t scaled = (int32_t)(DAC_TABLE[i] >> 2) - 16384;
        if (scaled > 32767) scaled = 32767;
        if (scaled < -32768) scaled = -32768;
        dacLut[i] = (int16_t)scaled;
    }
    dacSwing = (int32_t)dacLut[4095] - (int32_t)dacLut[0];

    for (int i = 0; i < 3; ++i) recalcPhaseInc(i);
    updateFilterCoeff();
    
    Serial.printf("SID: %lu Hz, Quality=%d\n", sampleRate, currentQuality);
}

void SID::initPWM(uint8_t audio_pin) {
    gpio_set_function(audio_pin, GPIO_FUNC_NULL);
    gpio_init(audio_pin);
    gpio_set_dir(audio_pin, GPIO_OUT);
    gpio_put(audio_pin, 0);
    busy_wait_us(100);
    
    gpio_set_function(audio_pin, GPIO_FUNC_PWM);
    slice_num = pwm_gpio_to_slice_num(audio_pin);
    
    pwm_set_wrap(slice_num, 511);
    pwm_set_clkdiv(slice_num, 1.0f);
    pwm_set_gpio_level(audio_pin, 256);
    pwm_set_enabled(slice_num, true);
    
    Serial.printf("PWM init: GPIO%d slice %d\n", audio_pin, slice_num);
}

// cambia modalita runtime
void SID::setQualityMode(QualityMode mode) {
    if (currentQuality == mode) return;
    
    currentQuality = mode;
    
    // Adatta intervallo sync
    switch (mode) {
        case QUALITY_FULL:
            syncInterval = 22;
            Serial.println("SID: QUALITY_FULL (max fidelity)");
            break;
        case QUALITY_BALANCED:
            syncInterval = 44;
            Serial.println("SID: QUALITY_BALANCED (optimized)");
            break;
        case QUALITY_FAST:
            syncInterval = 44;
            Serial.println("SID: QUALITY_FAST (minimum overhead)");
            break;
    }
}

// chiama versione appropriata alla modalita corrente
HOT int16_t SID::audioTick() {
    switch (currentQuality) {
        case QUALITY_FULL:
            return audioTick_Full();
        case QUALITY_BALANCED:
            return audioTick_Balanced();
        case QUALITY_FAST:
            return audioTick_Fast();
        default:
            return audioTick_Full();
    }
}


// VERSIONE 1: full
HOT int16_t SID::audioTick_Full() {
    // Scritture ai registri (coda con il ciclo emulato, o percorso classico)
    serviceRegisterWrites();
    
    // rendering voci (oscillatori, sync, ring, noise, inviluppi)
    int16_t out[3];
    renderVoices(out);
    
    int16_t o0 = out[0] - (out[0] >> 2);
    int16_t o1 = out[1] - (out[1] >> 2);
    int16_t o2 = out[2] - (out[2] >> 2);
    
    // mix con filtro completo
    uint8_t filtMask = resFilt & 0x0F;
    int32_t filtered = 0;
    int32_t unfiltered = 0;
    
    if (filtMask & 0x01) filtered += o0; else unfiltered += o0;
    if (filtMask & 0x02) filtered += o1; else unfiltered += o1;
    if (filtMask & 0x04) filtered += o2; else if (!(modeVol & 0x80)) unfiltered += o2;   // 3OFF
    
    int16_t filteredOut = applyMultiFilter_Full(filtered);
    int32_t finalMix = (int32_t)filteredOut + unfiltered;
    
    // volume
    uint8_t vol = modeVol & 0x0F;
    finalMix = outputStage(finalMix, vol);
    
    // Soft limiter
    if (finalMix > 26000) {
        int32_t over = finalMix - 26000;
        finalMix = 26000 + (over >> 2);
    } else if (finalMix < -26000) {
        int32_t over = finalMix + 26000;
        finalMix = -26000 + (over >> 2);
    }
    
    if (finalMix > 30000) finalMix = 30000;
    if (finalMix < -30000) finalMix = -30000;
    
    int16_t sample = (int16_t)finalMix;
    
    // anti-aliasing (solo FULL)
    sample = applyAntiAliasing(sample);
    
    // v2: nessuna uscita PWM. Il campione ritornato va a AudioOut (I2S).
    
    return sample;
}

// VERSIONE 2: bilanciato (filtro 32-bit, sync ridotto)
HOT int16_t SID::audioTick_Balanced() {
    // Scritture ai registri (coda con il ciclo emulato, o percorso classico)
    serviceRegisterWrites();
    
    // rendering voci (oscillatori, sync, ring, noise, inviluppi)
    int16_t out[3];
    renderVoices(out);
    
    int16_t o0 = out[0] - (out[0] >> 2);
    int16_t o1 = out[1] - (out[1] >> 2);
    int16_t o2 = out[2] - (out[2] >> 2);
    
    // filtro semplificato (32-bit)
    uint8_t filtMask = resFilt & 0x0F;
    int32_t filtered = 0;
    int32_t unfiltered = 0;
    
    if (filtMask & 0x01) filtered += o0; else unfiltered += o0;
    if (filtMask & 0x02) filtered += o1; else unfiltered += o1;
    if (filtMask & 0x04) filtered += o2; else if (!(modeVol & 0x80)) unfiltered += o2;   // 3OFF
    
    int16_t filteredOut = applyMultiFilter_Balanced(filtered);
    int32_t finalMix = (int32_t)filteredOut + unfiltered;
    
    // Volume
    uint8_t vol = modeVol & 0x0F;
    finalMix = outputStage(finalMix, vol);
    
    if (finalMix > 30000) finalMix = 30000;
    if (finalMix < -30000) finalMix = -30000;
    
    int16_t sample = (int16_t)finalMix;

    // v2: nessuna uscita PWM. Il campione ritornato va a AudioOut (I2S).
    
    return sample;
}


// VERSIONE 3: fast (minimo overhead)
HOT int16_t SID::audioTick_Fast() {
    // Scritture ai registri (coda con il ciclo emulato, o percorso classico)
    serviceRegisterWrites();
    
    // rendering voci (oscillatori, sync, ring, noise, inviluppi)
    int16_t out[3];
    renderVoices(out);
    
    int16_t o0 = out[0] - (out[0] >> 2);
    int16_t o1 = out[1] - (out[1] >> 2);
    int16_t o2 = out[2] - (out[2] >> 2);
    
    // mix diretto (filtro semplificato)
    uint8_t filtMask = resFilt & 0x0F;
    if ((modeVol & 0x80) && !(filtMask & 0x04)) o2 = 0;   // 3OFF
    int32_t finalMix = (int32_t)o0 + o1 + o2;
    
    if (filtMask != 0) {
        finalMix = applyFilter_Fast(finalMix);
    }
    
    // Volume
    uint8_t vol = modeVol & 0x0F;
    finalMix = outputStage(finalMix, vol);
    
    if (finalMix > 30000) finalMix = 30000;
    if (finalMix < -30000) finalMix = -30000;
    
    int16_t sample = (int16_t)finalMix;
    
    // v2: nessuna uscita PWM. Il campione ritornato va a AudioOut (I2S).
    
    return sample;
}

// ============================================
// filtri - 3 VERSIONI
// ============================================

// VERSIONE FULL (con 64-bit math)
HOT int16_t SID::applyMultiFilter_Full(int32_t sum) {
    uint8_t filtMask = resFilt & 0x0F;
    
    bool lp = (modeVol & 0x10) != 0;
    bool bp = (modeVol & 0x20) != 0;
    bool hp = (modeVol & 0x40) != 0;
    bool useFilter = (lp || bp || hp) && (filtMask != 0);
    
    if (!useFilter) {
        if (sum > 32767) sum = 32767;
        if (sum < -32768) sum = -32768;
        return (int16_t)sum;
    }
    
    int32_t input = sum >> 3;
    int32_t f = filter_w;
    
    const int32_t STATE_LIMIT = 50000;
    if (filter.vbp > STATE_LIMIT) filter.vbp = STATE_LIMIT;
    if (filter.vbp < -STATE_LIMIT) filter.vbp = -STATE_LIMIT;
    if (filter.vlp > STATE_LIMIT) filter.vlp = STATE_LIMIT;
    if (filter.vlp < -STATE_LIMIT) filter.vlp = -STATE_LIMIT;
    
    filter.hp = input - (filter.vlp >> 3) - (filter.vbp >> 3);
    if (filter.hp > 32767) filter.hp = 32767;
    if (filter.hp < -32768) filter.hp = -32768;
    
    int32_t bp_increment = (filter.hp * f) >> 14;     // v3: 32 bit, nessun overflow
    if (bp_increment > 8192) bp_increment = 8192;
    if (bp_increment < -8192) bp_increment = -8192;
    filter.vbp += bp_increment;
    
    int32_t lp_increment = (filter.vbp * f) >> 14;
    if (lp_increment > 8192) lp_increment = 8192;
    if (lp_increment < -8192) lp_increment = -8192;
    filter.vlp += lp_increment;
    
    int32_t output = 0;
    if (lp) output += filter.vlp >> 3;
    if (bp) output += filter.vbp >> 3;
    if (hp) output += filter.hp;
    
    uint8_t res = (resFilt >> 4) & 0x0F;
    if (res > 0) {
        int32_t fb = (filter.vbp * res) >> 7;
        if (fb > 4096) fb = 4096;
        if (fb < -4096) fb = -4096;
        output += fb;
    }
    
    output = output << 2;
    if (output > 32767) output = 32767;
    if (output < -32768) output = -32768;
    
    return (int16_t)output;
}

// VERSIONE BALANCED (32-bit math)
HOT int16_t SID::applyMultiFilter_Balanced(int32_t sum) {
    uint8_t filtMask = resFilt & 0x0F;
    
    bool lp = (modeVol & 0x10) != 0;
    bool bp = (modeVol & 0x20) != 0;
    bool hp = (modeVol & 0x40) != 0;
    bool useFilter = (lp || bp || hp) && (filtMask != 0);
    
    if (!useFilter) {
        if (sum > 32767) sum = 32767;
        if (sum < -32768) sum = -32768;
        return (int16_t)sum;
    }
    
    int32_t input = sum >> 3;
    int32_t f = filter_w;
    
    // State limiting
    const int32_t STATE_LIMIT = 40000;
    if (filter.vbp > STATE_LIMIT) filter.vbp = STATE_LIMIT;
    if (filter.vbp < -STATE_LIMIT) filter.vbp = -STATE_LIMIT;
    if (filter.vlp > STATE_LIMIT) filter.vlp = STATE_LIMIT;
    if (filter.vlp < -STATE_LIMIT) filter.vlp = -STATE_LIMIT;
    
    // ⚡ 32-bit math (invece di 64-bit)
    filter.hp = input - (filter.vlp >> 4) - (filter.vbp >> 4);
    
    int32_t bp_inc = (filter.hp * f) >> 14;
    filter.vbp += bp_inc;
    
    int32_t lp_inc = (filter.vbp * f) >> 14;
    filter.vlp += lp_inc;
    
    int32_t output = 0;
    if (lp) output += filter.vlp >> 4;
    if (bp) output += filter.vbp >> 4;
    if (hp) output += filter.hp;
    
    // Resonance semplificata
    uint8_t res = (resFilt >> 4) & 0x0F;
    if (res > 0) {
        int32_t fb = (filter.vbp * res) >> 8;
        if (fb > 4096) fb = 4096;
        if (fb < -4096) fb = -4096;
        output += fb;
    }
    
    output = output << 2;
    if (output > 32767) output = 32767;
    if (output < -32768) output = -32768;
    
    return (int16_t)output;
}

// VERSIONE FAST (single-pass lowpass)
HOT int16_t SID::applyFilter_Fast(int32_t sum) {
    // Filtro semplice single-pole lowpass
    static int32_t lp_state = 0;
    
    int32_t input = sum >> 2;
    int32_t coeff = filter_w >> 2;
    
    // Simple LP: y[n] = y[n-1] + k * (x[n] - y[n-1])
    lp_state += ((input - lp_state) * coeff) >> 12;
    
    int32_t output = lp_state << 2;
    
    if (output > 32767) output = 32767;
    if (output < -32768) output = -32768;
    
    return (int16_t)output;
}

// ============================================
// ADSR (modello del chip, come reSID)
// ============================================
// Il contatore di rate a 15 bit conta cicli C64; quando raggiunge il periodo della fase
// corrente l'inviluppo (8 bit) fa un passo. In decay/release i passi sono diradati dal
// contatore esponenziale (1..30). Il contatore NON si azzera al cambio del gate: se il nuovo
// periodo e' piu' corto del valore attuale, deve fare il giro di 0x8000 ("ADSR bug" del SID).
// Tempi: attacco = 256 passi x periodo (A=0: 2.3 ms ... A=15: 8.1 s), decay/release ~3 volte.

HOT void SID::updateADSR(int i, uint32_t cycles) {
    Voice& vv = v[i];
    uint32_t rc = vv.rate_counter;

    while (cycles) {
        uint8_t rateIdx;
        if (vv.envState == ENV_ATTACK) {
            rateIdx = (vv.ad >> 4) & 0x0F;
        } else if (vv.envState == ENV_DECAY_SUSTAIN) {
            rateIdx = vv.ad & 0x0F;
        } else {
            rateIdx = vv.sr & 0x0F;
        }
        const uint32_t period = RATE_PERIODS[rateIdx];
        const uint32_t toNext = (rc < period) ? (period - rc) : (0x8000u - rc + period);
        if (cycles < toNext) {
            rc = (rc + cycles) & 0x7FFF;
            break;
        }
        cycles -= toNext;
        rc = 0;

        // Passo di rate: in attack sempre, in decay/release ogni expPeriod passi
        if (vv.envState != ENV_ATTACK && ++vv.expCounter != vv.expPeriod) {
            continue;
        }
        vv.expCounter = 0;
        if (vv.holdZero) {
            continue;
        }

        switch (vv.envState) {
            case ENV_ATTACK:
                vv.env = (vv.env + 1) & 0xFF;
                if (vv.env == 0xFF) {
                    vv.envState = ENV_DECAY_SUSTAIN;
                }
                break;
            case ENV_DECAY_SUSTAIN:
                if (vv.env != (uint16_t)(((vv.sr >> 4) & 0x0F) * 0x11)) {
                    vv.env = (vv.env - 1) & 0xFF;
                }
                break;
            default:   // ENV_RELEASE
                vv.env = (vv.env - 1) & 0xFF;
                break;
        }

        // Periodo esponenziale secondo il livello raggiunto (soglie del chip)
        switch (vv.env) {
            case 0xFF: vv.expPeriod = 1;  break;
            case 0x5D: vv.expPeriod = 2;  break;
            case 0x36: vv.expPeriod = 4;  break;
            case 0x1A: vv.expPeriod = 8;  break;
            case 0x0E: vv.expPeriod = 16; break;
            case 0x06: vv.expPeriod = 30; break;
            case 0x00: vv.expPeriod = 1; vv.holdZero = true; break;
            default: break;
        }
    }

    vv.rate_counter = (uint16_t)rc;
}

// ============================================
// RENDERING DELLE TRE VOCI
// ============================================
// Sorgente di sync/ring: voce 0 <- voce 2, voce 1 <- voce 0, voce 2 <- voce 1.

// Frazione di campione (Q16, 0..65535) trascorsa tra un fronte e la fine del campione,
// dato l'avanzamento dell'accumulatore dopo il fronte (excess <= inc).
inline uint32_t SID::blepFraction(const Voice& vv, uint32_t excess) const {
    uint32_t d = ((excess >> vv.blepShift) * vv.blepRecip) >> 12;
    return d > 65535u ? 65535u : d;
}

// Livello DAC di dente di sega o pulse (forma d'onda pura) alla posizione pos dell'accumulatore
inline int32_t SID::blepLevel(const Voice& vv, uint32_t pos) const {
    const uint16_t x = (pos >> 12) & 0x0FFF;
    if ((vv.ctrl & 0xF0) == 0x20) {
        return dacLut[x];
    }
    return dacLut[(x >= (vv.pwReg & 0x0FFF)) ? 0x0FFF : 0];
}

// Correzione PolyBLEP a 2 campioni per un salto J (unita' DAC) avvenuto d (Q16) prima
// della fine del campione: prev = campione precedente, cur = campione corrente.
static inline void addBlep(int32_t& prev, int32_t& cur, int32_t J, uint32_t dQ16) {
    const int32_t d = (int32_t)(dQ16 >> 1);            // Q15
    const int32_t e = 32768 - d;                       // 1 - d
    const int32_t d2 = (d * d) >> 15;
    const int32_t e2 = (e * e) >> 15;
    prev += (J * d2) >> 16;                            // +J/2 * d^2
    cur  -= (J * e2) >> 16;                            // -J/2 * (1-d)^2
}

HOT void SID::renderVoices(int16_t out[3]) {
    // Cicli C64 trascorsi in questo campione (44 o 45 a 22050 Hz)
    const uint32_t cycles = sampleCycles;     // calcolati in serviceRegisterWrites()

    uint32_t oldPh[3];
    uint32_t rawPh[3];

    // 1) Oscillatori: accumulatore a 24 bit, clock del noise sul fronte di salita del bit 19
    for (int i = 0; i < 3; i++) {
        Voice& vv = v[i];
        vv.msbRise = false;
        oldPh[i] = vv.phase;
        if (vv.ctrl & 0x08) {          // TEST: accumulatore fermo a 0
            vv.phase = 0;
            oldPh[i] = 0;
            rawPh[i] = 0;
            continue;
        }
        const uint32_t old = vv.phase;
        const uint32_t raw = old + vv.inc;          // < 2^25, nessun overflow
        rawPh[i] = raw;
        vv.phase = raw & 0xFFFFFF;
        vv.msbRise = !(old & 0x800000) && (vv.phase & 0x800000);

        uint32_t clocks = ((raw + 0x80000u) >> 20) - ((old + 0x80000u) >> 20);
        while (clocks--) {
            const uint32_t bit = ((vv.lfsr >> 22) ^ (vv.lfsr >> 17)) & 1u;
            vv.lfsr = ((vv.lfsr << 1) | bit) & 0x7FFFFF;
        }
    }

    // 2) Hard sync: azzera l'accumulatore quando quello della sorgente supera il bit 23.
    //    Posizione ricalcolata al punto esatto del campione in cui e' avvenuto il reset.
    uint32_t synced[3];
    uint32_t syncSince[3];          // avanzamento della sorgente dopo il fronte
    bool doSync[3];
    for (int i = 0; i < 3; i++) {
        const Voice& src = v[SYNC_SRC[i]];
        doSync[i] = (v[i].ctrl & 0x02) && src.msbRise && src.inc && !(v[i].ctrl & 0x08);
        if (doSync[i]) {
            syncSince[i] = src.phase - 0x800000u;
            synced[i] = (uint32_t)(((uint64_t)v[i].inc * syncSince[i]) / src.inc) & 0xFFFFFF;
        }
    }
    for (int i = 0; i < 3; i++) {
        if (doSync[i]) {
            v[i].phase = synced[i];
        }
    }

    // 3) Forme d'onda, PolyBLEP, inviluppi, ampiezza
    for (int i = 0; i < 3; i++) {
        Voice& vv = v[i];
        updateADSR(i, cycles);

        const uint16_t wave = voiceWave(i);
        if (i == 2) {
            sidReadRegs[0x1B] = (uint8_t)(wave >> 4);      // OSC3
            sidReadRegs[0x1C] = (uint8_t)vv.env;           // ENV3
        }

        const uint8_t sel = vv.ctrl & 0xF0;
        int32_t cur = sel ? (int32_t)waveToDac(wave) : 0;
        int32_t prev = vv.blepHeld;

#if SID_POLYBLEP
        // Solo dente di sega o pulse puri e oscillatore in moto
        if ((sel == 0x20 || sel == 0x40) && !(vv.ctrl & 0x08) && vv.inc) {
            const uint32_t oldP = oldPh[i];
            const uint32_t raw = rawPh[i];
            // Con il sync, i fronti valgono solo fino all'istante del reset
            const uint32_t limit = doSync[i] ? raw - synced[i] : raw;
            const bool isSaw = (sel == 0x20);
            const uint32_t pw = vv.pwReg & 0x0FFF;

            // Riavvolgimento a 2^24: dente 4095 -> 0, pulse alto -> basso (se 0 < PW)
            if (oldP < 0x1000000u && limit >= 0x1000000u && (isSaw || pw)) {
                addBlep(prev, cur, -dacSwing, blepFraction(vv, raw - 0x1000000u));
            }
            // Fronte di salita del pulse a PW (anche dopo il riavvolgimento)
            if (!isSaw && pw) {
                const uint32_t T = pw << 12;
                if (oldP < T && limit >= T) {
                    addBlep(prev, cur, dacSwing, blepFraction(vv, raw - T));
                }
                const uint32_t T2 = T + 0x1000000u;
                if (oldP < T2 && limit >= T2) {
                    addBlep(prev, cur, dacSwing, blepFraction(vv, raw - T2));
                }
            }
            // Reset dell'hard sync: salto dal livello all'istante del reset al livello in 0
            if (doSync[i]) {
                const Voice& src = v[SYNC_SRC[i]];
                const int32_t J = blepLevel(vv, 0) - blepLevel(vv, limit & 0xFFFFFF);
                if (J) {
                    addBlep(prev, cur, J, blepFraction(src, syncSince[i]));
                }
                // Dopo il reset il pulse puo' risalire a PW entro lo stesso campione
                if (!isSaw && pw && synced[i] >= (pw << 12)) {
                    addBlep(prev, cur, dacSwing, blepFraction(vv, synced[i] - (pw << 12)));
                }
            }
        }
#endif

        vv.blepHeld = cur;     // un campione di ritardo: il campione precedente ora e' completo
        if (prev > 32767) prev = 32767;
        if (prev < -32768) prev = -32768;
        out[i] = (int16_t)((prev * (int32_t)vv.env) >> 8);
    }
}

// medoti comuni

HOT void SID::recalcPhaseInc(int i) {
    uint64_t temp = (uint64_t)v[i].freqReg * PHASE_K;
    v[i].inc = (uint32_t)(temp >> 16);

    // PolyBLEP: frazione = excess / inc senza divisioni per campione.
    // inc ridotto a < 4096 con uno shift, reciproco Q28: (excess >> sh) * recip < 2^28.
    uint8_t sh = 0;
    while ((v[i].inc >> sh) >= 4096u) {
        sh++;
    }
    const uint32_t reduced = v[i].inc >> sh;
    v[i].blepShift = sh;
    v[i].blepRecip = reduced ? ((1u << 28) / reduced) : 0;
}

void SID::updateFilterCoeff() {
    uint16_t fc = ((uint16_t)fcLo & 0x07) | ((uint16_t)fcHi << 3);
    // v3: intero (prima float software): w = 2*pi*f/fs, f = 30 + 11970*fc/2047, filter_w = w*16384
    uint64_t num = (uint64_t)102944u * (30u * 2047u + 11970u * (uint32_t)fc);   // 2*pi*16384 ~ 102944
    uint32_t w = (uint32_t)(num / ((uint64_t)2047u * sampleRate));
    if (w > 24576) w = 24576;     // 1.5
    if (w < 163)   w = 163;       // 0.01
    filter_w = (uint16_t)w;
}

// Applica subito una scrittura a un registro, come fa il chip.
HOT void SID::writeReg(uint8_t reg, uint8_t value) {
    if (reg < 21) {
        const int vi = (reg >= 14) ? 2 : (reg >= 7) ? 1 : 0;
        Voice& vv = v[vi];
        switch (reg - vi * 7) {
            case 0:
                vv.freqReg = (vv.freqReg & 0xFF00) | value;
                recalcPhaseInc(vi);
                break;
            case 1:
                vv.freqReg = (vv.freqReg & 0x00FF) | ((uint16_t)value << 8);
                recalcPhaseInc(vi);
                break;
            case 2:
                vv.pwReg = (vv.pwReg & 0x0F00) | value;
                break;
            case 3:
                vv.pwReg = (vv.pwReg & 0x00FF) | ((uint16_t)(value & 0x0F) << 8);
                break;
            case 4: {
                const uint8_t oldCtrl = vv.ctrl;
                vv.ctrl = value;
                // Gate: cambia solo lo stato; il rate counter prosegue (comportamento del chip)
                if (!(oldCtrl & 0x01) && (value & 0x01)) {
                    vv.envState = ENV_ATTACK;
                    vv.holdZero = false;
                } else if ((oldCtrl & 0x01) && !(value & 0x01)) {
                    vv.envState = ENV_RELEASE;
                }
                // TEST: accumulatore e noise azzerati finche' e' attivo; al rilascio il noise riparte
                if (!(oldCtrl & 0x08) && (value & 0x08)) {
                    vv.phase = 0;
                    vv.lfsr = 0;
                } else if ((oldCtrl & 0x08) && !(value & 0x08)) {
                    vv.lfsr = 0x7FFFF8;
                }
                break;
            }
            case 5:
                vv.ad = value;
                break;
            default:
                vv.sr = value;
                break;
        }
        return;
    }

    switch (reg) {
        case 0x15:
            if ((value & 0x07) != fcLo) {
                fcLo = value & 0x07;
                updateFilterCoeff();
            }
            break;
        case 0x16:
            if (value != fcHi) {
                fcHi = value;
                updateFilterCoeff();
            }
            break;
        case 0x17:
            resFilt = value;
            break;
        case 0x18:
            modeVol = value;
            break;
        default:
            break;      // 0x19..0x1F: registri di sola lettura o inesistenti
    }
}

// Percorso classico: applica l'ultimo valore dei registri cambiati (SID player, boot, coda piena)
HOT void SID::syncFromSharedRegs() {
    uint32_t changed = sid_get_and_clear_changed();
    while (changed) {
        const uint8_t reg = (uint8_t)__builtin_ctz(changed);
        changed &= changed - 1;
        writeReg(reg, sid_read_register_core1(reg));
    }
}

// Prima di ogni campione: calcola i cicli del campione e applica le scritture che gli spettano.
HOT void SID::serviceRegisterWrites() {
    cycleAccQ16 += cyclesPerSampleQ16;
    sampleCycles = cycleAccQ16 >> 16;
    cycleAccQ16 &= 0xFFFF;

    if (!g_sidQueueOn) {
        if (++syncCounter >= syncInterval) {
            syncCounter = 0;
            syncFromSharedRegs();
        }
        return;
    }

    // Scritture con ciclo <= fine di questo campione, in ordine (anche piu' d'una per registro)
    const uint32_t end = sidClock + sampleCycles;
    uint16_t tail = sidQueueTail;
    const uint16_t head = sidQueueHead;
    __compiler_memory_barrier();
    while (tail != head) {
        const SidWrite& w = sidQueue[tail];
        const int32_t ahead = (int32_t)(w.cycle - end);
        if (ahead > 0) {
            if (ahead <= SID_QUEUE_MAX_LEAD) {
                break;                      // tocca a un campione successivo
            }
            sidClock = w.cycle;             // orologio non allineato (avvio, stallo): riallinea
        }
        writeReg(w.reg, w.value);
        tail = (uint16_t)((tail + 1) & (SID_QUEUE_SIZE - 1));
    }
    __compiler_memory_barrier();
    sidQueueTail = tail;

    // Scritture finite sul percorso classico perche' la coda era piena
    if (sidRegChanged) {
        syncFromSharedRegs();
    }

    if (!timelineFrozen) {
        sidClock += sampleCycles;
    }
}

// Offset DC del mixer moltiplicato dal volume (digi), poi passa-alto ~16 Hz come l'uscita del C64.
HOT int32_t SID::outputStage(int32_t mix, uint8_t vol) {
    const int32_t x = ((mix + SID_DIGI_DC) * (int32_t)vol) >> 4;
    int32_t y = x - dcX1 + ((dcY1 * dcR) >> 15);
    dcX1 = x;
    if (y > 60000) y = 60000;
    if (y < -60000) y = -60000;
    dcY1 = y;
    return y;
}

// Triangolo: bit 11..22 dell'accumulatore, ripiegati dal bit 23 (0..4095).
// Ring modulation: il bit 23 usato per ripiegare e' XOR con quello della voce sorgente.
inline uint16_t SID::triWave(int i) const {
    const uint32_t ph = v[i].phase;
    uint32_t msb = ph & 0x800000;
    if (v[i].ctrl & 0x04) {
        msb ^= v[SYNC_SRC[i]].phase & 0x800000;
    }
    return (uint16_t)(((msb ? ~ph : ph) >> 11) & 0x0FFF);
}

inline uint16_t SID::sawWave(uint32_t ph) const {
    return (ph >> 12) & 0x0FFF;
}

// Pulse: alto quando i 12 bit alti dell'accumulatore sono >= PW (con TEST sempre alto)
inline uint16_t SID::pulseWave(uint32_t ph, uint16_t pw, uint8_t ctrl) const {
    if (ctrl & 0x08) {
        return 0x0FFF;
    }
    return (((ph >> 12) & 0x0FFF) >= (pw & 0x0FFF)) ? 0x0FFF : 0;
}

// Noise: 8 bit del registro a 23 bit sui bit 11..4 dell'uscita (mantenuti tra un clock e l'altro)
inline uint16_t SID::noiseWave(const Voice& vv) const {
    const uint32_t r = vv.lfsr;
    return (uint16_t)(((r & 0x400000) >> 11) |
                      ((r & 0x100000) >> 10) |
                      ((r & 0x010000) >> 7)  |
                      ((r & 0x002000) >> 5)  |
                      ((r & 0x000800) >> 4)  |
                      ((r & 0x000080) >> 1)  |
                      ((r & 0x000010) << 1)  |
                      ((r & 0x000004) << 2));
}

// Forma d'onda selezionata. Le combinate sono approssimate con AND (le tabelle reali del
// chip sono un passo successivo); il noise combinato con altre forme da' AND come nel chip.
HOT uint16_t SID::voiceWave(int i) const {
    const Voice& vv = v[i];
    const uint8_t sel = vv.ctrl & 0xF0;
    switch (sel) {
        case 0x00: return 0;
        case 0x10: return triWave(i);
        case 0x20: return sawWave(vv.phase);
        case 0x40: return pulseWave(vv.phase, vv.pwReg, vv.ctrl);
        case 0x80: return noiseWave(vv);
        default: break;
    }
    uint16_t w = 0x0FFF;
    if (sel & 0x10) w &= triWave(i);
    if (sel & 0x20) w &= sawWave(vv.phase);
    if (sel & 0x40) w &= pulseWave(vv.phase, vv.pwReg, vv.ctrl);
    if (sel & 0x80) w &= noiseWave(vv);
    return w;
}

inline int16_t SID::waveToDac(uint16_t wave) const {
    return dacLut[wave & 0x0FFF];   // v3: tabella gia' scalata e saturata
}

inline int16_t SID::applyAntiAliasing(int16_t input) {
    const int16_t B0 = 4022;
    const int16_t B1 = 8044;
    const int16_t B2 = 4022;
    const int16_t A1 = 7912;
    const int16_t A2 = -7602;
    
    int32_t scaled_input = (int32_t)input >> 1;
    
    int32_t acc = (int32_t)B0 * scaled_input;
    acc += (int32_t)B1 * (aa_x1 >> 1);
    acc += (int32_t)B2 * (aa_x2 >> 1);
    acc -= (int32_t)A1 * (aa_y1 >> 1);
    acc -= (int32_t)A2 * (aa_y2 >> 1);
    
    acc = acc >> 14;
    if (acc > 32767) acc = 32767;
    if (acc < -32768) acc = -32768;
    
    int16_t y0 = (int16_t)acc;
    
    aa_x2 = aa_x1;
    aa_x1 = input;
    aa_y2 = aa_y1;
    aa_y1 = y0;
    
    return y0;
}