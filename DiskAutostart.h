/*
 * Questo file fa parte del progetto Pi64.
 *
 * Rilasciato sotto licenza GNU General Public License v3.0.
 */
// Avvio automatico di un D64: scrive LOAD"*",8,1 e poi RUN nel buffer di tastiera del KERNAL.
#pragma once
class cpu;

void autostartArm();                 // chiamare prima di emuLoop(), col BASIC gia' avviato
void autostartService(cpu& c);       // core0, una volta per frame
