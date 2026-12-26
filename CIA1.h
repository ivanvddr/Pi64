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

#ifndef CIA1_H
#define CIA1_H

#include "PS2Keyboard.h"
#include "FunduinoJoystick.h"
#include "hot.h"
#include "CIACore.h"
#include "JoystickRouter.h"
#include <stdint.h>

class PS2Keyboard;
class cpu;

extern volatile bool joystickInputDisabled;

class CIA1 {
private:
    // Porte
    uint8_t portA, portB;
    uint8_t ddrA, ddrB;

    // Timer, ICR, TOD e SDR: nucleo comune 6526 (CIACore.h)
    CiaCore core;

    // FLAG pin
    bool flag_pin_state;
    bool flag_pin_last_state;

    // References
    cpu* _cpu;
    PS2Keyboard* keyboard;
    FunduinoJoystick* joystickPort1;
    FunduinoJoystick* joystickPort2;

    // Joystick ports
    uint8_t joystick1, joystick2;

    // Metodi privati
    uint8_t getEffectivePortA();
    uint8_t getEffectivePortB();

public:
    CIA1();

    // Linea IRQ della CIA1 (livello): la CPU la controlla prima di ogni istruzione
    inline bool hasIRQ() const {
        return core.line();
    }

    // Cicli fino al prossimo underflow che attiva l'IRQ (0xFFFFFFFF se nessuno):
    // emuLoop ferma la CPU li' (player musicali e digi su timer CIA al ciclo giusto)
    inline uint32_t cyclesToIrq() const {
        return core.cyclesToInterrupt();
    }

    // Latch del timer A (velocita' dei brani SID con temporizzazione CIA)
    inline uint16_t timerALatch() const {
        return core.taLatch;
    }

    void setJoysticks(FunduinoJoystick* joy1, FunduinoJoystick* joy2) {
        joystickPort1 = joy1;
        joystickPort2 = joy2;

        if (joy1) {
            Serial.printf("[CIA1] Joystick Port 1 connected\n");
        }
        if (joy2) {
            Serial.printf("[CIA1] Joystick Port 2 connected\n");
        }
    }

    void init(cpu* cpuRef, PS2Keyboard* keyboard);
    void reset();

    HOT_INL(cia1_read) inline uint8_t read(uint8_t address) {
        address &= 0x0F;

        switch (address) {
            case 0x00: // Port A - Keyboard columns (OUTPUT) + Joystick 2
                {
                    uint8_t effective = (portA & ddrA) | ((~ddrA) & 0xFF);

                    // v2: unico joystick fisico, instradato sulla porta C64 2 (CIA1 Port A)
                    if (!joystickInputDisabled && joystickPort1 && g_joyPort == 2) {
                        uint8_t joy2State = joystickPort1->read();
                        effective &= joy2State;
                    }

                    return effective;
                }

            case 0x01: // Port B - Keyboard rows (INPUT) + Joystick 1
                {
                    uint8_t result = 0xFF;

                    // scansione tastiera
                    if (keyboard) {
                        uint8_t columnSelect = getEffectivePortA();
                        result = keyboard->scanKeyboard(~columnSelect);
                    }

                    // Combina con output bits
                    result = (result & ~ddrB) | (portB & ddrB);
                    result = core.applyTimerOutputs(result);

                    // v2: unico joystick fisico, instradato sulla porta C64 1 (CIA1 Port B)
                    if (!joystickInputDisabled && joystickPort1 && g_joyPort == 1) {
                        uint8_t joy1State = joystickPort1->read();
                        result &= joy1State;
                    }

                    return result;
                }

            case 0x02: // DDR A
                return ddrA;

            case 0x03: // DDR B
                return ddrB;

            default:   // $04-$0F: timer, TOD, SDR, ICR, CRA, CRB
                return core.read(address);
        }
    }

    HOT_INL(cia1_write) inline void write(uint8_t address, uint8_t value) {
        address &= 0x0F;

        switch (address) {
            case 0x00: // Port A - Keyboard columns
                portA = value;
                break;

            case 0x01: // Port B
                portB = value;
                break;

            case 0x02: // DDR A
                ddrA = value;
                break;

            case 0x03: // DDR B
                ddrB = value;
                break;

            default:   // $04-$0F
                core.write(address, value);
                break;
        }
    }

    // Avanza timer/TOD/SDR di 'cycles' cicli phi2
    HOT_INL(cia1_update) inline void update(uint32_t cycles) {
        core.update(cycles);
    }

    void setKeyboard(PS2Keyboard* kb) { keyboard = kb; }
    void setJoystick1(uint8_t value) { joystick1 = value; }
    void setJoystick2(uint8_t value) { joystick2 = value; }
    void setFlagPin(bool state);

    void setTOD(uint8_t hour, uint8_t min, uint8_t sec, uint8_t tenth);
    void setTODAlarm(uint8_t hour, uint8_t min, uint8_t sec, uint8_t tenth);

    // Interrupt flags
    static const uint8_t INT_TIMER_A = 0x01;
    static const uint8_t INT_TIMER_B = 0x02;
    static const uint8_t INT_TOD_ALARM = 0x04;
    static const uint8_t INT_SERIAL = 0x08;
    static const uint8_t INT_FLAG = 0x10;
};

#endif
