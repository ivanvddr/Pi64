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

#ifndef SID_SHARED_H
#define SID_SHARED_H

#include "configs.h"
#include "hardware/sync.h"
#include <stdint.h>

// Variabili SID condivise
extern volatile uint8_t  sidRegs[0x20];
extern volatile uint32_t sidRegChanged;
extern volatile uint8_t  sidReadRegs[0x20];

// ============================================================================
// Coda delle scritture con il ciclo C64 in cui avvengono (core0 -> core1)
// ============================================================================
// Ogni scrittura viene messa in fila con il suo ciclo emulato; il SID la applica al campione
// corrispondente, senza perdere le scritture intermedie (gate ribattuti, digi via $D418).
// Attiva solo durante l'emulazione (emuLoop); SID player e boot usano il percorso classico.
#define SID_QUEUE_SIZE 512                  // potenza di 2: 4 KB, ~60 ms di digi a 8 kHz

struct SidWrite {
    uint32_t cycle;
    uint8_t  reg;
    uint8_t  value;
};

extern SidWrite          sidQueue[SID_QUEUE_SIZE];
extern volatile uint16_t sidQueueHead;      // scrive core0
extern volatile uint16_t sidQueueTail;      // scrive core1
extern volatile bool     g_sidQueueOn;
extern volatile uint32_t g_sidQueueOverflows;

// Ciclo emulato corrente (core0): base della chiamata a execCPU + cicli gia' eseguiti in essa
extern volatile uint32_t g_cpuExecBase;     // impostata da emuLoop prima di ogni execCPU
extern int32_t           g_cpuExecTick;     // budget della chiamata corrente (execCPU)
extern int32_t           clockgoal6502;     // cicli che mancano alla fine della chiamata (cpu.cpp)

inline uint32_t sid_current_cycle() {
    return g_cpuExecBase + (uint32_t)(g_cpuExecTick - clockgoal6502);
}

// scrittura veloce (Core0) - Lock minimo
inline void sid_write_register(uint8_t reg, uint8_t value) {
    if (reg >= 0x20) return;
    
    // scrivo senza lock (singola scrittura atomica su RP2040): serve anche alle letture
    sidRegs[reg] = value;
    
    if (g_sidQueueOn) {
        const uint16_t head = sidQueueHead;
        const uint16_t next = (uint16_t)((head + 1) & (SID_QUEUE_SIZE - 1));
        if (next != sidQueueTail) {
            sidQueue[head].cycle = sid_current_cycle();
            sidQueue[head].reg = reg;
            sidQueue[head].value = value;
            __compiler_memory_barrier();
            sidQueueHead = next;
            return;
        }
        g_sidQueueOverflows++;              // coda piena: ripiego sul percorso classico
    }
    
    // aggiorno flag con operazione atomica
    __atomic_or_fetch(&sidRegChanged, (1UL << reg), __ATOMIC_RELAXED);
}


// lettura (Core1) - Lock minimo
inline uint8_t sid_read_register_core1(uint8_t reg) {
    if (reg >= 0x20) return 0xFF;
    return sidRegs[reg];  // Lettura diretta (atomica su 8-bit)
}

inline uint32_t sid_get_and_clear_changed() {
    // swap atomico: leggo e azzero in un colpo solo
    return __atomic_exchange_n(&sidRegChanged, 0, __ATOMIC_RELAXED);
}

// =====================
// Lettura registri (Core0 legge da Core1)
// =====================
inline uint8_t sid_read_register(uint8_t reg) {
    if (reg >= 0x20) return 0xFF;
    
    if (reg < 0x19) {
        return sidRegs[reg];
    }
    
    switch (reg) {
        // POTX/POTY: senza paddle valgono $FF. Con 0 i giochi che leggono il secondo
        // tasto del C64 GS (Pang: pausa) lo vedono sempre premuto.
        case 0x19:
        case 0x1A:
            return 0xFF;
        case 0x1B:
        case 0x1C:
            return sidReadRegs[reg];
        default:
            return sidRegs[reg];
    }
}

#endif