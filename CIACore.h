/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Rilasciato sotto licenza GNU General Public License v3.0.
 */
// Nucleo comune delle due MOS 6526 (CIA1 e CIA2): timer A/B, registro interrupt (ICR),
// orologio TOD e registro seriale. Le due CIA differiscono solo per le porte e per la
// linea di uscita (IRQ per la CIA1, NMI per la CIA2), che restano nelle rispettive classi.
//
// Comportamento del chip riprodotto qui:
//  - i due timer sono INDIPENDENTI: il timer B conta i cicli phi2 anche a timer A fermo
//    (le voci di Impossible Mission e Ghostbusters usano il timer B della CIA2 con A fermo);
//  - piu' underflow nello stesso aggiornamento e ricarica che conserva i cicli in eccesso
//    (periodo = latch + 1), cosi' la frequenza degli interrupt non deriva;
//  - modo cascata: il timer B conta gli underflow del timer A (CNT e' alto sul C64);
//  - i bit di ICR si accendono SEMPRE all'underflow, anche se l'interrupt e' mascherato
//    (molti programmi fanno polling di $DC0D/$DD0D); la linea si attiva con flag & mask;
//  - TOD in BCD con latch in lettura delle ore, stop in scrittura delle ore, ripartenza in
//    scrittura dei decimi, allarme (CRB bit 7) e base 50/60 Hz (CRA bit 7) dal clock PAL;
//  - SDR in uscita: un byte = 16 underflow del timer A, poi flag SP.
#ifndef CIA_CORE_H
#define CIA_CORE_H

#include <stdint.h>
#include "hot.h"

#ifndef CIA_ALWAYS_INLINE
#define CIA_ALWAYS_INLINE inline __attribute__((always_inline))
#endif

struct CiaCore {
    static const uint8_t INT_TIMER_A = 0x01;
    static const uint8_t INT_TIMER_B = 0x02;
    static const uint8_t INT_TOD_ALARM = 0x04;
    static const uint8_t INT_SERIAL = 0x08;
    static const uint8_t INT_FLAG = 0x10;

    // Un decimo di secondo del TOD in cicli PAL (985248 Hz): 5 o 6 periodi della rete a 50 Hz
    static const uint32_t TOD_TENTH_50HZ = 98525;    // CRA bit 7 = 1 (ingresso 50 Hz)
    static const uint32_t TOD_TENTH_60HZ = 118230;   // CRA bit 7 = 0 (60 Hz) con rete a 50 Hz: TOD piu' lento, come sul C64 reale

    uint16_t taCounter, taLatch;
    uint16_t tbCounter, tbLatch;
    uint8_t  cra, crb;                 // registri di controllo (senza il bit strobe "force load")
    uint8_t  icrFlags, icrMask;
    bool     pbA, pbB;                 // flip-flop d'uscita PB6/PB7 dei timer

    uint8_t  tod[4];                   // decimi, secondi, minuti, ore(+PM bit 7), BCD
    uint8_t  alarm[4];
    uint8_t  todLatch[4];
    bool     todLatched;
    bool     todStopped;
    uint32_t todCycles;

    uint8_t  sdr;
    uint8_t  sdrUnderflows;            // underflow del timer A che mancano a fine byte (uscita)

    void reset() {
        taCounter = taLatch = 0xFFFF;
        tbCounter = tbLatch = 0xFFFF;
        cra = crb = 0;
        icrFlags = icrMask = 0;
        pbA = pbB = false;
        tod[0] = 0; tod[1] = 0; tod[2] = 0; tod[3] = 0x01;   // 01:00:00.0 AM come dopo il reset
        alarm[0] = alarm[1] = alarm[2] = alarm[3] = 0;
        todLatch[0] = todLatch[1] = todLatch[2] = todLatch[3] = 0;
        todLatched = false;
        todStopped = false;
        todCycles = 0;
        sdr = 0;
        sdrUnderflows = 0;
    }

    CIA_ALWAYS_INLINE bool line() const { return (icrFlags & icrMask) != 0; }

    // Cicli fino al prossimo underflow che attiva la linea d'interrupt (0xFFFFFFFF se nessuno).
    // emuLoop ferma la CPU li': l'interrupt parte al ciclo giusto.
    CIA_ALWAYS_INLINE uint32_t cyclesToInterrupt() const {
        uint32_t best = 0xFFFFFFFFu;
        const bool aRun = (cra & 0x01) != 0;
        if (aRun && (icrMask & INT_TIMER_A)) {
            best = (uint32_t)taCounter + 1u;
        }
        if ((crb & 0x01) && (icrMask & INT_TIMER_B)) {
            const uint8_t mode = (crb >> 5) & 0x03;
            uint32_t t = 0xFFFFFFFFu;
            if (mode == 0) {
                t = (uint32_t)tbCounter + 1u;
            } else if (mode >= 2 && aRun) {
                if (!(cra & 0x08) || tbCounter == 0) {
                    t = (uint32_t)taCounter + 1u + (uint32_t)tbCounter * ((uint32_t)taLatch + 1u);
                }
            }
            if (t < best) best = t;
        }
        return best;
    }

    // Avanza il timer A; restituisce il numero di underflow avvenuti
    CIA_ALWAYS_INLINE uint32_t stepA(uint32_t cycles) {
        if (taCounter >= cycles) {
            taCounter -= (uint16_t)cycles;
            return 0;
        }
        const uint32_t excess = cycles - taCounter - 1u;   // cicli trascorsi dopo il primo underflow
        uint32_t n = 1;
        if (cra & 0x08) {                                 // one-shot: si ferma e ricarica
            cra &= (uint8_t)~0x01;
            taCounter = taLatch;
        } else {
            const uint32_t period = (uint32_t)taLatch + 1u;
            n += excess / period;
            taCounter = (uint16_t)(taLatch - excess % period);
        }
        icrFlags |= INT_TIMER_A;
        if (cra & 0x04) {
            if (n & 1u) pbA = !pbA;
        }
        return n;
    }

    CIA_ALWAYS_INLINE void stepB(uint32_t counts) {
        if (tbCounter >= counts) {
            tbCounter -= (uint16_t)counts;
            return;
        }
        const uint32_t excess = counts - tbCounter - 1u;
        uint32_t n = 1;
        if (crb & 0x08) {
            crb &= (uint8_t)~0x01;
            tbCounter = tbLatch;
        } else {
            const uint32_t period = (uint32_t)tbLatch + 1u;
            n += excess / period;
            tbCounter = (uint16_t)(tbLatch - excess % period);
        }
        icrFlags |= INT_TIMER_B;
        if (crb & 0x04) {
            if (n & 1u) pbB = !pbB;
        }
    }

    CIA_ALWAYS_INLINE void update(uint32_t cycles) {
        uint32_t aUnderflows = 0;
        if (cra & 0x01) {
            aUnderflows = stepA(cycles);
        }
        if (crb & 0x01) {
            const uint8_t mode = (crb >> 5) & 0x03;
            const uint32_t counts = (mode == 0) ? cycles : (mode >= 2 ? aUnderflows : 0u);
            if (counts) stepB(counts);
        }
        if (aUnderflows && sdrUnderflows) {
            if (aUnderflows >= sdrUnderflows) {
                sdrUnderflows = 0;
                icrFlags |= INT_SERIAL;
            } else {
                sdrUnderflows -= (uint8_t)aUnderflows;
            }
        }
        if (!todStopped) {
            todCycles += cycles;
            const uint32_t period = (cra & 0x80) ? TOD_TENTH_50HZ : TOD_TENTH_60HZ;
            if (todCycles >= period) {
                todCycles -= period;
                tickTod();
            }
        }
    }

    static uint8_t bcdInc(uint8_t v) {
        v++;
        if ((v & 0x0F) > 9) v = (uint8_t)((v & 0xF0) + 0x10);
        return v;
    }

    HOT_INL(ciacore_tickTod) void tickTod() {
        uint8_t t = (uint8_t)(tod[0] + 1);
        if (t > 9) {
            t = 0;
            uint8_t s = bcdInc(tod[1]);
            if (s >= 0x60) {
                s = 0;
                uint8_t m = bcdInc(tod[2]);
                if (m >= 0x60) {
                    m = 0;
                    uint8_t pm = tod[3] & 0x80;
                    uint8_t h = tod[3] & 0x1F;
                    if (h == 0x11) {
                        h = 0x12;
                        pm ^= 0x80;                // 11 -> 12 cambia AM/PM
                    } else if (h == 0x12) {
                        h = 0x01;
                    } else {
                        h = bcdInc(h);
                    }
                    tod[3] = (uint8_t)(h | pm);
                }
                tod[2] = m;
            }
            tod[1] = s;
        }
        tod[0] = t;
        if (tod[0] == alarm[0] && tod[1] == alarm[1] && tod[2] == alarm[2] && tod[3] == alarm[3]) {
            icrFlags |= INT_TOD_ALARM;
        }
    }

    // Uscita dei timer su PB6/PB7 (CRx bit 1): sostituisce i bit della porta B letta
    CIA_ALWAYS_INLINE uint8_t applyTimerOutputs(uint8_t pb) const {
        if (cra & 0x02) pb = (uint8_t)((pb & ~0x40) | (((cra & 0x04) ? pbA : false) ? 0x40 : 0));
        if (crb & 0x02) pb = (uint8_t)((pb & ~0x80) | (((crb & 0x04) ? pbB : false) ? 0x80 : 0));
        return pb;
    }

    // Registri $04-$0F
    CIA_ALWAYS_INLINE uint8_t read(uint8_t reg) {
        switch (reg) {
            case 0x04: return (uint8_t)(taCounter & 0xFF);
            case 0x05: return (uint8_t)(taCounter >> 8);
            case 0x06: return (uint8_t)(tbCounter & 0xFF);
            case 0x07: return (uint8_t)(tbCounter >> 8);
            case 0x08: {
                const uint8_t v = todLatched ? todLatch[0] : tod[0];
                todLatched = false;                      // la lettura dei decimi libera il latch
                return v;
            }
            case 0x09: return todLatched ? todLatch[1] : tod[1];
            case 0x0A: return todLatched ? todLatch[2] : tod[2];
            case 0x0B:
                if (!todLatched) {                       // la lettura delle ore congela la lettura
                    todLatch[0] = tod[0]; todLatch[1] = tod[1];
                    todLatch[2] = tod[2]; todLatch[3] = tod[3];
                    todLatched = true;
                }
                return todLatch[3];
            case 0x0C: return sdr;
            case 0x0D: {
                uint8_t v = icrFlags;
                if (icrFlags & icrMask) v |= 0x80;
                icrFlags = 0;                            // la lettura azzera i flag e libera la linea
                return v;
            }
            case 0x0E: return cra;
            case 0x0F: return crb;
            default:   return 0xFF;
        }
    }

    CIA_ALWAYS_INLINE void write(uint8_t reg, uint8_t value) {
        switch (reg) {
            case 0x04: taLatch = (uint16_t)((taLatch & 0xFF00) | value); break;
            case 0x05:
                taLatch = (uint16_t)((taLatch & 0x00FF) | (value << 8));
                if (!(cra & 0x01)) taCounter = taLatch;  // a timer fermo il latch alto carica il contatore
                break;
            case 0x06: tbLatch = (uint16_t)((tbLatch & 0xFF00) | value); break;
            case 0x07:
                tbLatch = (uint16_t)((tbLatch & 0x00FF) | (value << 8));
                if (!(crb & 0x01)) tbCounter = tbLatch;
                break;
            case 0x08:
                if (crb & 0x80) {
                    alarm[0] = value & 0x0F;
                } else {
                    tod[0] = value & 0x0F;
                    todStopped = false;                  // scrivere i decimi fa ripartire il TOD
                    todCycles = 0;
                }
                break;
            case 0x09:
                if (crb & 0x80) alarm[1] = value & 0x7F; else tod[1] = value & 0x7F;
                break;
            case 0x0A:
                if (crb & 0x80) alarm[2] = value & 0x7F; else tod[2] = value & 0x7F;
                break;
            case 0x0B:
                if (crb & 0x80) {
                    alarm[3] = value & 0x9F;
                } else {
                    tod[3] = value & 0x9F;
                    todStopped = true;                   // scrivere le ore ferma il TOD
                }
                break;
            case 0x0C:
                sdr = value;
                if (cra & 0x40) sdrUnderflows = 16;     // uscita seriale: 8 bit x 2 underflow
                break;
            case 0x0D:
                if (value & 0x80) icrMask |= (value & 0x1F);
                else              icrMask &= (uint8_t)~(value & 0x1F);
                break;
            case 0x0E:
                if ((value & 0x01) && !(cra & 0x01)) pbA = true;   // avvio: PB6 alto (modo toggle)
                if (value & 0x10) taCounter = taLatch;  // force load (strobe, non memorizzato)
                cra = value & (uint8_t)~0x10;
                break;
            case 0x0F:
                if ((value & 0x01) && !(crb & 0x01)) pbB = true;
                if (value & 0x10) tbCounter = tbLatch;
                crb = value & (uint8_t)~0x10;
                break;
            default:
                break;
        }
    }

    // Pin FLAG: fronte di discesa
    CIA_ALWAYS_INLINE void flagEdge() { icrFlags |= INT_FLAG; }
};

#endif
