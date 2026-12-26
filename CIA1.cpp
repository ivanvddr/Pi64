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

#include "CIA1.h"
#include "cpu.h"
#include "PS2Keyboard.h"
#include <Arduino.h>

CIA1::CIA1() : _cpu(nullptr), keyboard(nullptr) {
    portA = 0xFF;
    portB = 0xFF;
    ddrA = 0x00;
    ddrB = 0x00;
    core.reset();
    flag_pin_state = true;
    flag_pin_last_state = true;
    joystickPort1 = nullptr;
    joystickPort2 = nullptr;
    joystick1 = 0xFF;
    joystick2 = 0xFF;
}

void CIA1::init(cpu* cpuRef, PS2Keyboard* kb) {
    _cpu = cpuRef;
    keyboard = kb;
    reset();
    Serial.println("CIA1 initialized");
}

void CIA1::reset() {
    portA = 0xFF;
    portB = 0xFF;
    ddrA = 0x00;
    ddrB = 0x00;

    // Timer, ICR, TOD, SDR
    core.reset();

    // FLAG pin
    flag_pin_state = true;
    flag_pin_last_state = true;

    // Joysticks
    joystick1 = 0xFF;
    joystick2 = 0xFF;

    Serial.println("CIA1 reset completed");
}

HOT uint8_t CIA1::getEffectivePortA() {
    // Valore effettivo: (data & ddr) | (~ddr & pull-up)
    return (uint8_t)((portA & ddrA) | ((~ddrA) & 0xFF));
}

HOT uint8_t CIA1::getEffectivePortB() {
    return (uint8_t)((portB & ddrB) | ((~ddrB) & 0xFF));
}

void CIA1::setFlagPin(bool state) {
    flag_pin_last_state = flag_pin_state;
    flag_pin_state = state;

    // Fronte di discesa (1->0)
    if (flag_pin_last_state && !flag_pin_state) {
        core.flagEdge();
    }
}

static inline uint8_t cia1ToBCD(uint8_t value) {
    return (uint8_t)(((value / 10) << 4) | (value % 10));
}

// Ore in formato 0-23: il TOD del 6526 usa 1-12 + bit PM
static inline uint8_t cia1HourToTod(uint8_t hour) {
    hour %= 24;
    const uint8_t pm = (hour >= 12) ? 0x80 : 0x00;
    uint8_t h12 = hour % 12;
    if (h12 == 0) h12 = 12;
    return (uint8_t)(cia1ToBCD(h12) | pm);
}

void CIA1::setTOD(uint8_t hour, uint8_t min, uint8_t sec, uint8_t tenth) {
    core.tod[3] = cia1HourToTod(hour);
    core.tod[2] = cia1ToBCD(min % 60);
    core.tod[1] = cia1ToBCD(sec % 60);
    core.tod[0] = tenth % 10;
}

void CIA1::setTODAlarm(uint8_t hour, uint8_t min, uint8_t sec, uint8_t tenth) {
    core.alarm[3] = cia1HourToTod(hour);
    core.alarm[2] = cia1ToBCD(min % 60);
    core.alarm[1] = cia1ToBCD(sec % 60);
    core.alarm[0] = tenth % 10;
}
