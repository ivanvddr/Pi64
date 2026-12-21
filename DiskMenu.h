/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
// Menu a popup per scegliere il disco D64 (BASIC). Si apre con FIRE + SKIP premuti insieme.
// Gira interamente su core1, dove vive il TFT.
#pragma once
#include <Arduino.h>
#include "configs.h"

#if DISK_ENABLE
void diskMenuEnable(bool en);
bool diskMenuIsOpen();               // true: core1 non presenta i frame C64 (lo schermo e' del menu)
void diskMenuService();              // core1, ogni ~2 ms
#else
inline bool diskMenuIsOpen() { return false; }
inline void diskMenuService() {}
#endif
