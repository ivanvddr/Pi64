/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
// Dischi D64 in modalita' BASIC: elenco dei file in DISK_DIR, mount/eject, drive virtuale.
//
// Regola: SOLO core0 tocca la SD (elenco, apertura, lettura settori). Il menu a popup, che gira
// su core1 perche' e' lui il proprietario del TFT, chiede le operazioni tramite una piccola
// casella postale e aspetta il risultato (continuando a servire l'audio).
#pragma once
#include <Arduino.h>
#include "configs.h"

#if DISK_ENABLE
// Da handleBasic(), prima di C64loop(): attiva trap CPU, servizio core0 e menu core1
void diskSetEnabled(bool en);
// Core0: da chiamare a ogni slice di emuLoop()
void diskService();
// Modalita' giochi: monta il D64 scelto nel browser e prepara l'avvio automatico
bool diskStartGame(const char* path);

// ---- API per il menu (core1) ----
bool        diskRequestList();            // rilegge la cartella DISK_DIR
uint8_t     diskCount();
const char* diskName(uint8_t i);
bool        diskListTruncated();          // ci sono piu' file di DISK_MAX_FILES
int         diskMountedIndex();           // indice dell'ultimo elenco, -1 = nessun disco
bool        diskRequestMount(uint8_t idx);
bool        diskRequestEject();
#else
inline void diskSetEnabled(bool) {}
inline void diskService() {}
inline bool diskStartGame(const char*) { return false; }
#endif
