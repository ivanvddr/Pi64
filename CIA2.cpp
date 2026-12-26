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
#include "CIA2.h"
#include "cpu.h"
#include "vic2.h"

CIA2::CIA2() : _cpu(nullptr), _vic2(nullptr) {
    portA = 0xFF;
    portB = 0xFF;
    ddrA = 0x00;
    ddrB = 0x00;
    core.reset();
    flag_pin_state = true;
    flag_pin_last_state = true;
}

void CIA2::init(cpu* cpuRef, vic2* vic2Ref) {
    _cpu = cpuRef;
    _vic2 = vic2Ref;
    reset();
    Serial.println("CIA2 initialized");
}

void CIA2::reset() {
    // Port A: bit 0-1 controllano VIC bank (output), bit 2-7 per serial/RS232
    portA = 0x03;           // Bit 0-1 alti = VIC bank 0 (invertito: ~0x03 & 0x03 = 0)
    portB = 0xFF;           // Port B input pull-up
    ddrA = 0x3F;            // Bit 0-5 output (VIC bank + serial), 6-7 input
    ddrB = 0x00;            // Port B tutto input di default

    // Timer, ICR, TOD, SDR
    core.reset();

    // Reset FLAG pin
    flag_pin_state = true;
    flag_pin_last_state = true;

    // Applica VIC banking iniziale
    updateVICBank();

    Serial.printf("CIA2 reset: VIC Bank=%d, Port A=$%02X, DDR A=$%02X\n",
                  getVICBank(), portA, ddrA);
}

HOT uint8_t CIA2::getEffectivePortA() {
    // Valore effettivo: (data & ddr) | (~ddr & pull-up)
    return (uint8_t)((portA & ddrA) | ((~ddrA) & 0xFF));
}

HOT uint8_t CIA2::getEffectivePortB() {
    return (uint8_t)((portB & ddrB) | ((~ddrB) & 0xFF));
}

HOT void CIA2::updateVICBank() {
    if (!_vic2) return;

    // VIC banking: bit 0-1 di Port A, INVERTITI (gli ingressi leggono 1 grazie ai pull-up)
    uint8_t effective = getEffectivePortA();
    uint8_t vicBank = (~effective) & 0x03;

    _vic2->setMemoryBank(vicBank);
}

void CIA2::setFlagPin(bool state) {
    flag_pin_last_state = flag_pin_state;
    flag_pin_state = state;

    if (flag_pin_last_state && !flag_pin_state) {
        core.flagEdge();
    }
}

HOT uint8_t CIA2::getVICBank() {
    uint8_t effective = getEffectivePortA();
    return (~effective) & 0x03;
}

void CIA2::setSerialClock(bool state) {
    if (ddrA & 0x10) {
        if (state) portA |= 0x10;
        else portA &= ~0x10;
    }
}

void CIA2::setSerialData(bool state) {
    if (ddrA & 0x20) {
        if (state) portA |= 0x20;
        else portA &= ~0x20;
    }
}

bool CIA2::getSerialClock() {
    return (getEffectivePortA() & 0x10) != 0;
}

bool CIA2::getSerialData() {
    return (getEffectivePortA() & 0x20) != 0;
}

void CIA2::debugState() {
    Serial.println("=== CIA2 Debug State ===");
    Serial.printf("Port A: $%02X (DDR: $%02X, Effective: $%02X)\n",
                  portA, ddrA, getEffectivePortA());
    Serial.printf("Port B: $%02X (DDR: $%02X, Effective: $%02X)\n",
                  portB, ddrB, getEffectivePortB());
    Serial.printf("VIC Bank: %d (Base: $%04X)\n", getVICBank(), getVICBank() * 0x4000);
    Serial.printf("Interrupts: Flags=$%02X, Mask=$%02X\n", core.icrFlags, core.icrMask);
    debugTimers();
    debugTOD();
    Serial.println("========================");
}

void CIA2::debugTimers() {
    Serial.printf("Timer A: $%04X/$%04X CRA=$%02X\n", core.taCounter, core.taLatch, core.cra);
    Serial.printf("Timer B: $%04X/$%04X CRB=$%02X\n", core.tbCounter, core.tbLatch, core.crb);
}

void CIA2::debugTOD() {
    Serial.printf("TOD: %02X:%02X:%02X.%X %s (%s)\n",
                  core.tod[3] & 0x1F, core.tod[2], core.tod[1], core.tod[0],
                  (core.tod[3] & 0x80) ? "PM" : "AM",
                  core.todStopped ? "STOP" : "RUN");
}
