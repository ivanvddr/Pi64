#pragma once
#include <Arduino.h>
// Porta C64 a cui e' collegato l'unico joystick fisico (1 o 2).
extern volatile uint8_t g_joyPort;
extern volatile bool    g_portSwitchRequested;
void portSwitchISR();
// Chiamare dal loop di core0: esegue lo switch e posta il messaggio OSD.
void joyPortService();
