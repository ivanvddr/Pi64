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

#include "SID_shared.h"

// ============================================
// Variabili condivise SID
// ============================================
volatile uint8_t  sidRegs[0x20]      = {0};
volatile uint32_t sidRegChanged      = 0;
volatile uint8_t  sidReadRegs[0x20]  = {0};

// Coda delle scritture (vedi SID_shared.h)
SidWrite          sidQueue[SID_QUEUE_SIZE];
volatile uint16_t sidQueueHead = 0;
volatile uint16_t sidQueueTail = 0;
volatile bool     g_sidQueueOn = false;
volatile uint32_t g_sidQueueOverflows = 0;

volatile uint32_t g_cpuExecBase = 0;
int32_t           g_cpuExecTick = 0;