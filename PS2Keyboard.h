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
#ifndef PS2KEYBOARD_H
#define PS2KEYBOARD_H

#include <Arduino.h>
#include "ps2.h"

//#define DEBUG_KEYBOARD

// LAYOUT TASTIERA
enum PS2KeyboardLayout {
    PS2_LAYOUT_US,  // Tastiera americana
    PS2_LAYOUT_IT   // Tastiera italiana
};

// Modalità operative
enum PS2KeyboardMode {
    PS2_MODE_DISABLED,
    PS2_MODE_CORE0,
    PS2_MODE_CORE1
};

class PS2Keyboard {
public:
    PS2Keyboard();
    
    // Init con layout selezionabile (default IT)
    void begin(int dataPin, int clkPin, PS2KeyboardLayout layout = PS2_LAYOUT_IT);
    
    // Selezione layout runtime
    void setLayout(PS2KeyboardLayout layout);
    PS2KeyboardLayout getLayout() const { return currentLayout; }
    static PS2KeyboardLayout getLayoutStatic() { return currentLayout; }   // usata dalla mappa scancode -> C64
    
    // Gestione modalità
    void setMode(PS2KeyboardMode mode);
    PS2KeyboardMode getMode() const { return currentMode; }
    
    // Processing: decodifica gli scancode ricevuti e aggiorna la matrice PS/2.
    // nowUs = base tempi per la durata minima di pressione (EmuCore passa i cicli
    // emulati, ~1 us/ciclo, cosi' la durata e' garantita in tempo C64).
    void processKeys(uint8_t maxKeys = 16);
    void processKeys(uint8_t maxKeys, uint32_t nowUs);

    // Rilascia tutti i tasti PS/2 (es. dopo reset/hot-plug della tastiera)
    void releaseAll();
    
    // Loop Core1
    static void core1_entry();
    
    // Scanning atomico per CIA1
    uint8_t scanKeyboard(uint8_t columnMask);
    
    // Matrix accessibile (per VirtualKeyboard, SkipKeys e test)
    static volatile uint8_t keyMatrix[8];
    // Matrice dei soli tasti PS/2 (scritta solo da processKeys). scanKeyboard()
    // combina le due, cosi' il PS/2 non cancella i tasti della tastiera virtuale.
    static volatile uint8_t ps2Matrix[8];
    static volatile bool processingEnabled;
    
    // DIAGNOSTICO: Contatori per debug
    static volatile uint32_t isrCallCount;
    static volatile uint32_t scancodeCount;
    static volatile uint32_t matrixUpdateCount;
    static uint32_t frameErrors() { return PS2_getFrameErrors(); }
    static uint32_t overflows() { return PS2_getOverflows(); }
    static uint32_t glitches() { return PS2_getGlitches(); }
    static uint8_t  pendingEvents();     // eventi in coda non ancora applicati alla matrice
    static uint32_t droppedEvents();     // eventi persi a coda piena
    
private:
    static int dataPin;
    static int clkPin;
    static PS2KeyboardMode currentMode;
    static PS2KeyboardLayout currentLayout;
    static PS2Keyboard* instance;
    
    // Gestione scancodes per multi-key
    void handleScancode(uint8_t scancode, uint32_t nowUs);
    void pressScancode(uint16_t key, uint32_t nowUs);
    void releaseScancode(uint16_t key, uint32_t nowUs);
    void applyQueuedEvents(uint32_t nowUs);
    void rebuildMatrix();
    
    // Loop Core1
    void core1_loop();
};

#endif