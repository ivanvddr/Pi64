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
#include "PS2Keyboard.h"

extern "C" {
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/gpio.h"
#include "hardware/timer.h"
}

// Il KERNAL legge la tastiera a ~60 Hz di tempo C64 (ogni ~16.4 ms) e riconosce una nuova
// pressione dello STESSO tasto solo se in una scansione intermedia lo vede rilasciato.
// L'emulazione v2 e' agganciata all'audio e puo' andare piu' lenta del tempo reale: pressione,
// rilascio e nuova pressione possono arrivare "compressi" in pochi ms di tempo C64 e il KERNAL
// non li vede. Per questo gli eventi passano da una coda e ogni cambio della matrice resta
// stabile almeno PS2_EVENT_GAP_US di tempo C64 (> una scansione) prima del successivo.
#define PS2_EVENT_GAP_US 20000u
#define PS2_MAX_HELD     16
#define PS2_QUEUE_SIZE   64          // potenza di 2

// Variabili statiche
int PS2Keyboard::dataPin = 0;
int PS2Keyboard::clkPin = 0;
volatile uint8_t PS2Keyboard::keyMatrix[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
volatile uint8_t PS2Keyboard::ps2Matrix[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
PS2KeyboardMode PS2Keyboard::currentMode = PS2_MODE_DISABLED;
PS2KeyboardLayout PS2Keyboard::currentLayout = PS2_LAYOUT_US;
PS2Keyboard* PS2Keyboard::instance = nullptr;
volatile bool PS2Keyboard::processingEnabled = true;

volatile uint32_t PS2Keyboard::isrCallCount = 0;
volatile uint32_t PS2Keyboard::scancodeCount = 0;
volatile uint32_t PS2Keyboard::matrixUpdateCount = 0;

// ═══════════════════════════════════════════════════
// MAPPATURA SCANCODE (set 2) -> MATRICE C64 [col = PA, row = PB]
// ═══════════════════════════════════════════════════
#define KF_SHIFT 0x01   // il tasto C64 richiede SHIFT (es. CRSR UP = SHIFT + CRSR DOWN)

struct ScancodeMapping {
    uint8_t scancode;
    uint8_t col;
    uint8_t row;
    uint8_t flags;
};

// Tasti senza prefisso E0
static const ScancodeMapping scancodeMap[] = {
    // Numeri
    {0x16, 7, 0, 0}, {0x1E, 7, 3, 0}, {0x26, 1, 0, 0}, {0x25, 1, 3, 0}, {0x2E, 2, 0, 0},
    {0x36, 2, 3, 0}, {0x3D, 3, 0, 0}, {0x3E, 3, 3, 0}, {0x46, 4, 0, 0}, {0x45, 4, 3, 0},

    // Lettere
    {0x15, 7, 6, 0}, {0x1D, 1, 1, 0}, {0x24, 1, 6, 0}, {0x2D, 2, 1, 0}, {0x2C, 2, 6, 0},
    {0x35, 3, 1, 0}, {0x3C, 3, 6, 0}, {0x43, 4, 1, 0}, {0x44, 4, 6, 0}, {0x4D, 5, 1, 0},
    {0x1C, 1, 2, 0}, {0x1B, 1, 5, 0}, {0x23, 2, 2, 0}, {0x2B, 2, 5, 0}, {0x34, 3, 2, 0},
    {0x33, 3, 5, 0}, {0x3B, 4, 2, 0}, {0x42, 4, 5, 0}, {0x4B, 5, 2, 0}, {0x1A, 1, 4, 0},
    {0x22, 2, 7, 0}, {0x21, 2, 4, 0}, {0x2A, 3, 7, 0}, {0x32, 3, 4, 0}, {0x31, 4, 7, 0},
    {0x3A, 4, 4, 0},

    // Simboli (posizioni su tastiera IT; con KB_LAYOUT = PS2_LAYOUT_US vale prima scancodeMapUS)
    {0x29, 7, 4, 0},   // SPACE
    {0x41, 5, 7, 0},   // ,
    {0x49, 5, 4, 0},   // .
    {0x4C, 6, 2, 0},   // ò        -> ;
    {0x52, 5, 5, 0},   // à        -> :   (prima era (7,3) = '2', errore)
    {0x5D, 6, 5, 0},   // ù        -> =   (prima '£'; '=' non era raggiungibile)
    {0x4E, 5, 3, 0},   // '        -> -
    {0x55, 5, 0, 0},   // ì        -> +
    {0x54, 5, 6, 0},   // è        -> @
    {0x5B, 6, 1, 0},   // +        -> *
    {0x61, 6, 7, 0},   // < >      -> /
    {0x4A, 6, 7, 0},   // -        -> /   (stessa posizione del '/' C64, a destra del '.')
    {0x0E, 7, 1, 0},   // \        -> <-  (in alto a sinistra come sul C64)

    // Tasti speciali
    {0x5A, 0, 1, 0},   // ENTER     -> RETURN
    {0x66, 0, 0, 0},   // BACKSPACE -> INST/DEL
    {0x76, 7, 7, 0},   // ESC       -> RUN/STOP
    {0x0D, 7, 2, 0},   // TAB       -> CTRL
    {0x14, 7, 5, 0},   // CTRL sx   -> C=

    // SHIFT
    {0x12, 1, 7, 0}, {0x59, 6, 4, 0},

    // Function keys (F2/F4/F6/F8 = SHIFT + F1/F3/F5/F7 come sul C64)
    {0x05, 0, 4, 0}, {0x06, 0, 4, KF_SHIFT},
    {0x04, 0, 5, 0}, {0x0C, 0, 5, KF_SHIFT},
    {0x03, 0, 6, 0}, {0x0B, 0, 6, KF_SHIFT},
    {0x83, 0, 3, 0}, {0x0A, 0, 3, KF_SHIFT},

    // Tastierino 8/2/4/6 come cursori (comportamento precedente, con UP/LEFT corretti)
    {0x75, 0, 7, KF_SHIFT}, {0x72, 0, 7, 0}, {0x6B, 0, 2, KF_SHIFT}, {0x74, 0, 2, 0},
};

// Tasti con prefisso E0. Solo questi: gli altri E0 (tasti multimediali, Windows,
// AltGr, ...) vengono ignorati invece di essere confusi con lettere.
static const ScancodeMapping extScancodeMap[] = {
    {0x75, 0, 7, KF_SHIFT},   // freccia su       -> CRSR UP
    {0x72, 0, 7, 0},          // freccia giu'     -> CRSR DOWN
    {0x6B, 0, 2, KF_SHIFT},   // freccia sinistra -> CRSR LEFT
    {0x74, 0, 2, 0},          // freccia destra   -> CRSR RIGHT
    {0x5A, 0, 1, 0},          // Enter tastierino -> RETURN
    {0x4A, 6, 7, 0},          // / tastierino     -> /
    {0x6C, 6, 3, 0},          // Home             -> CLR/HOME
    {0x71, 0, 0, 0},          // Canc             -> DEL
    {0x70, 0, 0, KF_SHIFT},   // Ins              -> INST
    {0x7D, 6, 6, 0},          // Pag su           -> freccia su C64
    {0x69, 6, 0, 0},          // Fine             -> £
    {0x14, 7, 5, 0},          // CTRL dx          -> C=
};

// Layout inglese (US/UK): stessi tasti per posizione, ma i tasti di punteggiatura danno il
// simbolo C64 scritto sul tasto quando esiste (; ' - = [ ] \). Senza SHIFT:
//   -  -> -      =  -> =      [  -> @      ]  -> *      \  -> +
//   ;  -> ;      '  -> :      `  -> <-     ,  .  /  invariati
// Con SHIFT valgono i simboli del C64 (es. SHIFT+2 = ", SHIFT+; = ]), come sulla tastiera originale.
// Gli altri tasti usano la tabella principale (comune ai due layout).
static const ScancodeMapping scancodeMapUS[] = {
    {0x4E, 5, 3, 0},   // - _      -> -
    {0x55, 6, 5, 0},   // = +      -> =
    {0x54, 5, 6, 0},   // [ {      -> @
    {0x5B, 6, 1, 0},   // ] }      -> *
    {0x5D, 5, 0, 0},   // \ |      -> +   (il '\' non esiste sul C64; '+' sarebbe altrimenti irraggiungibile)
    {0x4C, 6, 2, 0},   // ; :      -> ;
    {0x52, 5, 5, 0},   // ' "      -> :
    {0x0E, 7, 1, 0},   // ` ~      -> <-
    {0x4A, 6, 7, 0},   // / ?      -> /
};

static bool findMapping(uint16_t key, ScancodeMapping* out) {
    const bool ext = (key & 0x100) != 0;
    const uint8_t code = (uint8_t)(key & 0xFF);
    if (!ext && PS2Keyboard::getLayoutStatic() == PS2_LAYOUT_US) {
        for (size_t i = 0; i < sizeof(scancodeMapUS) / sizeof(ScancodeMapping); i++) {
            if (scancodeMapUS[i].scancode == code) {
                *out = scancodeMapUS[i];
                return true;
            }
        }
    }
    const ScancodeMapping* table = ext ? extScancodeMap : scancodeMap;
    const size_t count = ext ? (sizeof(extScancodeMap) / sizeof(ScancodeMapping))
                             : (sizeof(scancodeMap) / sizeof(ScancodeMapping));
    for (size_t i = 0; i < count; i++) {
        if (table[i].scancode == code) {
            *out = table[i];
            return true;
        }
    }
    return false;
}

// ═══════════════════════════════════════════════════
// STATO TASTI E CODA EVENTI
// ═══════════════════════════════════════════════════
// logicalKeys: tasti premuti secondo la tastiera (aggiornato subito, serve a scartare
//              le ripetizioni automatiche e i rilasci di tasti mai premuti).
// appliedKeys: tasti attualmente presenti nella matrice vista dal C64.
// eventQueue : pressioni/rilasci in attesa di essere applicati alla matrice.
struct HeldKey {
    uint16_t key;          // scancode | 0x100 se esteso (E0)
    uint8_t  col;
    uint8_t  row;
    uint8_t  flags;
};

struct KeyEvent {
    uint16_t key;
    bool     release;
};

static uint16_t logicalKeys[PS2_MAX_HELD];
static uint8_t  logicalCount = 0;

static HeldKey  appliedKeys[PS2_MAX_HELD];
static uint8_t  appliedCount = 0;

static KeyEvent eventQueue[PS2_QUEUE_SIZE];
static uint8_t  queueHead = 0, queueTail = 0;
static uint32_t lastApplyUs = 0;
static bool     anyApplied = false;
static uint32_t queueDrops = 0;

// Stato del parser dei prefissi
static bool    breakNext = false;
static bool    extNext = false;
static uint8_t pauseSkip = 0;

static int findLogical(uint16_t key) {
    for (uint8_t i = 0; i < logicalCount; i++) {
        if (logicalKeys[i] == key) {
            return i;
        }
    }
    return -1;
}

static int findApplied(uint16_t key) {
    for (uint8_t i = 0; i < appliedCount; i++) {
        if (appliedKeys[i].key == key) {
            return i;
        }
    }
    return -1;
}

static bool enqueueEvent(uint16_t key, bool release) {
    uint8_t next = (uint8_t)((queueHead + 1) & (PS2_QUEUE_SIZE - 1));
    if (next == queueTail) {
        queueDrops++;
        return false;
    }
    eventQueue[queueHead].key = key;
    eventQueue[queueHead].release = release;
    queueHead = next;
    return true;
}

static uint8_t queueDepth() {
    return (uint8_t)((queueHead - queueTail) & (PS2_QUEUE_SIZE - 1));
}

PS2Keyboard::PS2Keyboard() {
    instance = this;
}

void PS2Keyboard::begin(int data, int clk, PS2KeyboardLayout layout) {
    dataPin = data;
    clkPin = clk;
    currentLayout = layout;

    for (int i = 0; i < 8; i++) {
        keyMatrix[i] = 0xFF;
    }
    releaseAll();

    bool isrWasActive = (isrCallCount > 0);
    
    if (!isrWasActive) {
        isrCallCount = 0;
        scancodeCount = 0;
        matrixUpdateCount = 0;
        
        Serial.printf("PS/2 Keyboard: DATA=%d, CLK=%d (primo init)\n", dataPin, clkPin);
    } else {
        Serial.printf("PS/2 Keyboard: RE-INIT (preservo ISR count=%u)\n", isrCallCount);
    }

    PS2_init(dataPin, clkPin);
    setLayout(layout);
    PS2_setISRHook(&isrCallCount);
}

void PS2Keyboard::setLayout(PS2KeyboardLayout layout) {
    currentLayout = layout;
    
    switch (layout) {
        case PS2_LAYOUT_US:
            PS2_selectKeyMap((PS2Keymap_t*)&PS2Keymap_US);
            Serial.println("Keyboard layout: US");
            break;
            
        case PS2_LAYOUT_IT:
            PS2_selectKeyMap((PS2Keymap_t*)&PS2Keymap_IT);
            Serial.println("Keyboard layout: IT");
            break;
    }
}

void PS2Keyboard::setMode(PS2KeyboardMode mode) {
    currentMode = mode;
    
    switch (mode) {
        case PS2_MODE_DISABLED:
            processingEnabled = false;
            Serial.println("PS2Keyboard: DISABLED");
            break;
            
        case PS2_MODE_CORE0:
            processingEnabled = true;
            Serial.println("PS2Keyboard: CORE0 mode (timer)");
            break;
            
        case PS2_MODE_CORE1:
            processingEnabled = true;
            Serial.println("PS2Keyboard: CORE1 mode (loop)");
            break;
    }
}

void PS2Keyboard::releaseAll() {
    logicalCount = 0;
    appliedCount = 0;
    queueHead = queueTail = 0;
    anyApplied = false;
    breakNext = false;
    extNext = false;
    pauseSkip = 0;

    uint32_t irq_state = save_and_disable_interrupts();
    for (int i = 0; i < 8; i++) {
        ps2Matrix[i] = 0xFF;
    }
    restore_interrupts(irq_state);
}

void PS2Keyboard::processKeys(uint8_t maxKeys) {
    processKeys(maxKeys, time_us_32());
}

void PS2Keyboard::processKeys(uint8_t maxKeys, uint32_t nowUs) {
    if (!processingEnabled) {
        return;
    }
    
    uint8_t processed = 0;
    uint8_t scancode;
    
    while (processed < maxKeys && PS2_getScanCode(&scancode)) {
        scancodeCount++;
        handleScancode(scancode, nowUs);
        processed++;
    }

    applyQueuedEvents(nowUs);
}

uint8_t PS2Keyboard::pendingEvents() {
    return queueDepth();
}

uint32_t PS2Keyboard::droppedEvents() {
    return queueDrops;
}

// Applica alla matrice al massimo UN cambiamento ogni PS2_EVENT_GAP_US di tempo C64.
void PS2Keyboard::applyQueuedEvents(uint32_t nowUs) {
    while (queueTail != queueHead) {
        if (anyApplied && (uint32_t)(nowUs - lastApplyUs) < PS2_EVENT_GAP_US) {
            return;   // lo stato attuale non e' ancora stato visto da una scansione completa
        }

        KeyEvent ev = eventQueue[queueTail];
        queueTail = (uint8_t)((queueTail + 1) & (PS2_QUEUE_SIZE - 1));

        bool changed = false;
        int idx = findApplied(ev.key);
        if (ev.release) {
            if (idx >= 0) {
                for (uint8_t j = (uint8_t)idx; j + 1 < appliedCount; j++) {
                    appliedKeys[j] = appliedKeys[j + 1];
                }
                appliedCount--;
                changed = true;
            }
        } else if (idx < 0 && appliedCount < PS2_MAX_HELD) {
            ScancodeMapping m;
            if (findMapping(ev.key, &m)) {
                HeldKey& h = appliedKeys[appliedCount++];
                h.key = ev.key;
                h.col = m.col;
                h.row = m.row;
                h.flags = m.flags;
                changed = true;
            }
        }

        if (changed) {
            rebuildMatrix();
            lastApplyUs = nowUs;
            anyApplied = true;
            #ifdef DEBUG_KEYBOARD
            Serial.printf("%s %s0x%02X (in coda: %u)\n", ev.release ? "Release" : "Press",
                          (ev.key & 0x100) ? "E0 " : "", ev.key & 0xFF, queueDepth());
            #endif
            return;
        }
    }
}

void PS2Keyboard::handleScancode(uint8_t scancode, uint32_t nowUs) {
    // Pausa: E1 14 77 E1 F0 14 F0 77 -> ignorata (gli F0 interni non contano)
    if (pauseSkip) {
        if (scancode != 0xF0) {
            pauseSkip--;
        }
        return;
    }

    switch (scancode) {
        case 0xE1:
            pauseSkip = 2;
            breakNext = false;
            extNext = false;
            return;

        case 0xF0:
            breakNext = true;
            return;

        case 0xE0:
            extNext = true;
            return;

        case 0xAA:   // BAT ok: tastiera (ri)collegata o resettata
        case 0xFC:   // BAT fallito
        case 0x00:   // overrun del buffer della tastiera: i rilasci potrebbero essere persi
        case 0xFF:
            #ifdef DEBUG_KEYBOARD
            Serial.printf("PS/2: codice 0x%02X, rilascio tutti i tasti\n", scancode);
            #endif
            releaseAll();
            return;

        case 0xFA:   // ACK
        case 0xFE:   // resend
        case 0xEE:   // echo
            breakNext = false;
            extNext = false;
            return;

        default:
            break;
    }

    const bool isBreak = breakNext;
    const bool isExt = extNext;
    breakNext = false;
    extNext = false;

    // Shift "finti" inviati con frecce/Ins/Canc/Stamp quando NumLock e' attivo o
    // SHIFT e' premuto (E0 12, E0 59, E0 F0 12...): ignorarli, altrimenti premono o
    // rilasciano lo SHIFT del C64 a sproposito.
    if (isExt && (scancode == 0x12 || scancode == 0x59)) {
        return;
    }

    const uint16_t key = (uint16_t)scancode | (isExt ? 0x100 : 0);
    if (isBreak) {
        releaseScancode(key, nowUs);
    } else {
        pressScancode(key, nowUs);
    }
}

void PS2Keyboard::pressScancode(uint16_t key, uint32_t nowUs) {
    (void)nowUs;
    if (findLogical(key) >= 0) {
        return;   // ripetizione automatica (typematic): il C64 ha la sua
    }

    ScancodeMapping m;
    if (!findMapping(key, &m)) {
        #ifdef DEBUG_KEYBOARD
        Serial.printf("Scancode not mapped: %s0x%02X\n", (key & 0x100) ? "E0 " : "", key & 0xFF);
        #endif
        return;
    }

    if (logicalCount >= PS2_MAX_HELD) {
        return;
    }
    if (enqueueEvent(key, false)) {
        logicalKeys[logicalCount++] = key;
    }
}

void PS2Keyboard::releaseScancode(uint16_t key, uint32_t nowUs) {
    (void)nowUs;
    int idx = findLogical(key);
    if (idx < 0) {
        #ifdef DEBUG_KEYBOARD
        Serial.printf("Release of unpressed key: %s0x%02X\n", (key & 0x100) ? "E0 " : "", key & 0xFF);
        #endif
        return;
    }
    if (!enqueueEvent(key, true)) {
        return;   // coda piena: il tasto resta logicamente premuto, verra' ritentato al prossimo break
    }
    for (uint8_t j = (uint8_t)idx; j + 1 < logicalCount; j++) {
        logicalKeys[j] = logicalKeys[j + 1];
    }
    logicalCount--;
}

void PS2Keyboard::rebuildMatrix() {
    uint8_t m[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

    for (uint8_t i = 0; i < appliedCount; i++) {
        m[appliedKeys[i].col] &= (uint8_t)~(1u << appliedKeys[i].row);
        if (appliedKeys[i].flags & KF_SHIFT) {
            m[1] &= (uint8_t)~(1u << 7);   // LEFT SHIFT
        }
    }

    uint32_t irq_state = save_and_disable_interrupts();
    for (int i = 0; i < 8; i++) {
        ps2Matrix[i] = m[i];
    }
    __dmb();
    restore_interrupts(irq_state);

    matrixUpdateCount++;
}

uint8_t PS2Keyboard::scanKeyboard(uint8_t columnMask) {
    // Letture di byte singoli: atomiche, nessun bisogno di disabilitare gli IRQ
    // (che ritarderebbe il campionamento del clock PS/2).
    uint8_t result = 0xFF;
    
    for (int col = 0; col < 8; col++) {
        if (columnMask & (1 << col)) {
            result &= keyMatrix[col] & ps2Matrix[col];
        }
    }
    
    return result;
}

void PS2Keyboard::core1_entry() {
    if (instance) {
        instance->core1_loop();
    }
}

void PS2Keyboard::core1_loop() {
    Serial.println("PS2Keyboard Core1 loop started");
    
    const uint32_t POLL_INTERVAL_US = 1000;
    uint32_t next_poll = time_us_32();
    
    while (true) {
        while ((int32_t)(time_us_32() - next_poll) < 0) {
            tight_loop_contents();
        }
        
        if (processingEnabled) {
            processKeys(16);
        }
        
        next_poll += POLL_INTERVAL_US;
        
        uint32_t now = time_us_32();
        if ((int32_t)(now - next_poll) > (int32_t)(POLL_INTERVAL_US * 2)) {
            next_poll = now;
        }
    }
}
