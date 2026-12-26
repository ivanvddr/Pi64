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
#ifndef CIA2_H
#define CIA2_H

#include <stdint.h>
#include "hot.h"
#include "CIACore.h"
#include <Arduino.h>

class cpu;  // Forward declaration
class vic2; // Forward declaration

class CIA2 {
private:
    // Porte
    uint8_t portA, portB;               // Port data registers
    uint8_t ddrA, ddrB;                 // Data Direction Registers

    // Timer, ICR, TOD e SDR: nucleo comune 6526 (CIACore.h)
    CiaCore core;

    // FLAG pin
    bool flag_pin_state;
    bool flag_pin_last_state;

    // References
    cpu* _cpu;
    vic2* _vic2;

    // Metodi privati
    uint8_t getEffectivePortA();
    uint8_t getEffectivePortB();
    void updateVICBank();

public:
    CIA2();
    void init(cpu* cpuRef, vic2* vic2Ref);
    void reset();

    // Linea NMI della CIA2 (livello): la CPU scatta sul fronte di salita (cpu::execCPU)
    inline bool hasNMI() const {
        return core.line();
    }

    // Cicli fino al prossimo underflow (timer A o B, anche in cascata) che attiva l'NMI
    // (0xFFFFFFFF altrimenti). emuLoop ferma la CPU li', cosi' gli NMI arrivano al ciclo giusto
    // (digi a 4-10 kHz come le voci di Impossible Mission e Ghostbusters, che usano il timer B).
    inline uint32_t cyclesToNmi() const {
        return core.cyclesToInterrupt();
    }

    // Interfaccia principale
    HOT_INL(cia2_read) inline uint8_t read(uint8_t address) {
        address &= 0x0F;

        switch (address) {
            case 0x00: // Port A Data
                return getEffectivePortA();

            case 0x01: // Port B Data
                return core.applyTimerOutputs(getEffectivePortB());

            case 0x02: // Data Direction A
                return ddrA;

            case 0x03: // Data Direction B
                return ddrB;

            default:   // $04-$0F: timer, TOD, SDR, ICR, CRA, CRB
                return core.read(address);
        }
    }

    HOT_INL(cia2_write) inline void write(uint8_t address, uint8_t value) {
        address &= 0x0F;

        switch (address) {
            case 0x00: // Port A Data
                portA = value;
                updateVICBank();
                break;

            case 0x01: // Port B Data
                portB = value;
                break;

            case 0x02: // Data Direction A
                ddrA = value;
                updateVICBank();
                break;

            case 0x03: // Data Direction B
                ddrB = value;
                break;

            default:   // $04-$0F
                core.write(address, value);
                break;
        }
    }

    // Avanza timer/TOD/SDR di 'cycles' cicli phi2
    HOT_INL(cia2_update) inline void update(uint32_t cycles) {
        core.update(cycles);
    }

    // Controllo VIC-II banking
    uint8_t getVICBank();

    // FLAG pin control
    void setFlagPin(bool state);

    // Gestione seriale (per future espansioni)
    void setSerialClock(bool state);
    void setSerialData(bool state);
    bool getSerialClock();
    bool getSerialData();

    // Debug e diagnostica
    void debugState();
    void debugTimers();
    void debugTOD();

    // Interrupt flags
    static const uint8_t INT_TIMER_A = 0x01;
    static const uint8_t INT_TIMER_B = 0x02;
    static const uint8_t INT_TOD_ALARM = 0x04;
    static const uint8_t INT_SERIAL = 0x08;
    static const uint8_t INT_FLAG = 0x10;
};

#endif
