/*
 * Questo file fa parte del progetto Pi64.
 *
 * Rilasciato sotto licenza GNU General Public License v3.0.
 */
// Carica un .crt: la ROM va nella flash libera fra lo sketch e il filesystem LittleFS.
#pragma once
#include <Arduino.h>
#include <SD.h>

// Da chiamare PRIMA di avviare core1 e l'audio. nullptr = ok, altrimenti il messaggio d'errore.
const char* cartLoadFromFile(File& f);
