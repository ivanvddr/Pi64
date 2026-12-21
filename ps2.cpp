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
#include "ps2.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/timer.h"

// Ring buffer degli scancode: dimensione potenza di 2 (indici con maschera)
#define PS2_RX_BUFFER_SIZE 64
#define PS2_RX_BUFFER_MASK (PS2_RX_BUFFER_SIZE - 1)

// Se tra due fronti di clock passa piu' di questo tempo, il frame in corso e' perso
// e il decoder si riallinea. Un bit PS/2 dura 60..100 us (10..16.7 kHz).
#define PS2_BIT_TIMEOUT_US 500

// Filtro anti-glitch: un fronte vero arriva almeno 60 us dopo il precedente (clock max
// 16.7 kHz) e il clock resta basso 30..50 us. Fronti piu' ravvicinati, o con il clock gia'
// tornato alto quando l'ISR parte, sono disturbi (es. accoppiamento con BCLK I2S o display).
#define PS2_MIN_EDGE_US 20

// Priorita' NVIC del banco GPIO (0 = massima). Il PS/2 tollera ~30 us di latenza.
#define PS2_GPIO_IRQ_PRIORITY 0x40

#define BREAK 0x01
#define MODIFIER 0x02
#define SHIFT_L 0x04
#define SHIFT_R 0x08
#define ALTGR 0x10

int ps2DataPin;
int ps2ClkPin;

// Produttore: ISR (core0). Consumatore: PS2Keyboard::processKeys().
static volatile uint8_t rxBuffer[PS2_RX_BUFFER_SIZE];
static volatile uint8_t rxHead = 0;   // prossimo slot da scrivere (solo ISR)
static volatile uint8_t rxTail = 0;   // prossimo slot da leggere (solo consumatore)

// Diagnostica
static volatile uint32_t ps2FrameErrors = 0;   // start/parita'/stop errati o frame troncati
static volatile uint32_t ps2Overflows = 0;     // byte persi a buffer pieno
static volatile uint32_t ps2Glitches = 0;      // fronti di clock scartati dal filtro

// Stato del decoder (usato solo dentro l'ISR)
static uint8_t  rxBitCount = 0;
static uint8_t  rxData = 0;
static uint8_t  rxParity = 0;
static uint32_t rxLastEdgeUs = 0;

uint8_t CharBuffer = 0;
uint8_t UTF8next = 0;
const PS2Keymap_t *keymap = &PS2Keymap_IT;  // Default IT

volatile uint32_t* external_isr_counter = NULL;
static bool ps2_initialized = false;
static int  ps2HandlerPin = -1;    // pin su cui e' installato il raw handler

void PS2_setISRHook(volatile uint32_t* counter) {
    external_isr_counter = counter;
}

// ═══════════════════════════════════════════════════
// KEYMAP US
// ═══════════════════════════════════════════════════
const PS2Keymap_t PS2Keymap_US = {
	// without shift
	{0, PS2_F9, 0, PS2_F5, PS2_F3, PS2_F1, PS2_F2, PS2_F12,
	 0, PS2_F10, PS2_F8, PS2_F6, PS2_F4, PS2_TAB, '`', 0,
	 0, 0, 0, 0, 0, 'q', '1', 0,
	 0, 0, 'z', 's', 'a', 'w', '2', 0,
	 0, 'c', 'x', 'd', 'e', '4', '3', 0,
	 0, ' ', 'v', 'f', 't', 'r', '5', 0,
	 0, 'n', 'b', 'h', 'g', 'y', '6', 0,
	 0, 0, 'm', 'j', 'u', '7', '8', 0,
	 0, ',', 'k', 'i', 'o', '0', '9', 0,
	 0, '.', '/', 'l', ';', 'p', '-', 0,
	 0, 0, '\'', 0, '[', '=', 0, 0,
	 0, 0, PS2_ENTER, ']', 0, '\\', 0, 0,
	 0, 0, 0, 0, 0, 0, PS2_BACKSPACE, 0,
	 0, '1', 0, '4', '7', 0, 0, 0,
	 '0', '.', '2', '5', '6', '8', PS2_ESC, 0,
	 PS2_F11, '+', '3', '-', '*', '9', PS2_SCROLL, 0,
	 0, 0, 0, PS2_F7},
	// with shift
	{0, PS2_F9, 0, PS2_F5, PS2_F3, PS2_F1, PS2_F2, PS2_F12,
	 0, PS2_F10, PS2_F8, PS2_F6, PS2_F4, PS2_SHIFT_TAB, '~', 0,
	 0, 0, 0, 0, 0, 'Q', '!', 0,
	 0, 0, 'Z', 'S', 'A', 'W', '@', 0,
	 0, 'C', 'X', 'D', 'E', '$', '#', 0,
	 0, ' ', 'V', 'F', 'T', 'R', '%', 0,
	 0, 'N', 'B', 'H', 'G', 'Y', '^', 0,
	 0, 0, 'M', 'J', 'U', '&', '*', 0,
	 0, '<', 'K', 'I', 'O', ')', '(', 0,
	 0, '>', '?', 'L', ':', 'P', '_', 0,
	 0, 0, '"', 0, '{', '+', 0, 0,
	 0, 0, PS2_ENTER, '}', 0, '|', 0, 0,
	 0, 0, 0, 0, 0, 0, PS2_BACKSPACE, 0,
	 0, '1', 0, '4', '7', 0, 0, 0,
	 '0', '.', '2', '5', '6', '8', PS2_ESC, 0,
	 PS2_F11, '+', '3', '-', '*', '9', PS2_SCROLL, 0,
	 0, 0, 0, PS2_F7},
	0  // no AltGr
};

// ═══════════════════════════════════════════════════
// KEYMAP IT (layout italiano completo)
// ═══════════════════════════════════════════════════
const PS2Keymap_t PS2Keymap_IT = {
	// without shift (minuscole e caratteri base)
	{0, PS2_F9, 0, PS2_F5, PS2_F3, PS2_F1, PS2_F2, PS2_F12,
	 0, PS2_F10, PS2_F8, PS2_F6, PS2_F4, PS2_TAB, '\\', 0,  // 0x0E: backslash
	 0, 0, 0, 0, 0, 'q', '1', 0,
	 0, 0, 'z', 's', 'a', 'w', '2', 0,
	 0, 'c', 'x', 'd', 'e', '4', '3', 0,
	 0, ' ', 'v', 'f', 't', 'r', '5', 0,
	 0, 'n', 'b', 'h', 'g', 'y', '6', 0,
	 0, 0, 'm', 'j', 'u', '7', '8', 0,
	 0, ',', 'k', 'i', 'o', '0', '9', 0,
	 0, '.', '-', 'l', '\\', 'p', '\'', 0,  // IT: 0x4A=-  0x4C=ò  0x4E='
	 0, 0, '[', 0, '+', ']', 0, 0,  // IT: 0x52=è  0x54=+  0x55=ù
	 0, 0, PS2_ENTER, ';', 0, '<', 0, 0,  // IT: 0x5B=à  0x5D=<
	 0, 0, 0, 0, 0, 0, PS2_BACKSPACE, 0,
	 0, '1', 0, '4', '7', 0, 0, 0,
	 '0', '.', '2', '5', '6', '8', PS2_ESC, 0,
	 PS2_F11, '+', '3', '-', '*', '9', PS2_SCROLL, 0,
	 0, 0, 0, PS2_F7},
	 
	// with shift (maiuscole e simboli)
	{0, PS2_F9, 0, PS2_F5, PS2_F3, PS2_F1, PS2_F2, PS2_F12,
	 0, PS2_F10, PS2_F8, PS2_F6, PS2_F4, PS2_SHIFT_TAB, '|', 0,  // 0x0E: pipe
	 0, 0, 0, 0, 0, 'Q', '!', 0,
	 0, 0, 'Z', 'S', 'A', 'W', '"', 0,  // IT: Shift+2 = "
	 0, 'C', 'X', 'D', 'E', '$', '/', 0,  // IT: Shift+3 = £ (uso /)  Shift+4 = $
	 0, ' ', 'V', 'F', 'T', 'R', '%', 0,
	 0, 'N', 'B', 'H', 'G', 'Y', '&', 0,
	 0, 0, 'M', 'J', 'U', '/', '(', 0,  // IT: Shift+7 = &  Shift+8 = (
	 0, ';', 'K', 'I', 'O', '=', ')', 0,  // IT: Shift+9 = )  Shift+0 = =
	 0, ':', '_', 'L', '|', 'P', '?', 0,  // IT: Shift+- = _  Shift+' = ?
	 0, 0, '{', 0, '*', '}', 0, 0,  // IT: Shift+è = é  Shift++ = *  Shift+ù = §
	 0, 0, PS2_ENTER, ':', 0, '>', 0, 0,  // IT: Shift+à = °  Shift+< = >
	 0, 0, 0, 0, 0, 0, PS2_BACKSPACE, 0,
	 0, '1', 0, '4', '7', 0, 0, 0,
	 '0', '.', '2', '5', '6', '8', PS2_ESC, 0,
	 PS2_F11, '+', '3', '-', '*', '9', PS2_SCROLL, 0,
	 0, 0, 0, PS2_F7},
	 
	1,  // usa AltGr per caratteri speciali
	
	// with AltGr (caratteri speciali italiani)
	{0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, '#', 0, 0,  // AltGr+è = [
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, '{', '}', 0,  // AltGr+7 = {  AltGr+8 = }
	 0, 0, 0, 0, 0, ']', 0, 0,  // AltGr+9 = ]
	 0, 0, 0, '@', 0, 0, '`', 0,  // AltGr+ò = @  AltGr+' = `
	 0, 0, '[', 0, '~', ']', 0, 0,  // AltGr+è = [  AltGr++ = ~  AltGr+ù = ]
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0}
};

// ═══════════════════════════════════════════════════
// RICEZIONE PS/2 (raw GPIO IRQ, in RAM)
// ═══════════════════════════════════════════════════
// Si usa un "raw handler" del banco GPIO invece di gpio_set_irq_enabled_with_callback():
// il callback GPIO del pico-sdk e' UNO SOLO per core, e attachInterrupt() di Arduino
// (pulsanti SKIP, REBOOT, JOY PORT, KB TOGGLE) lo sovrascrive, staccando il PS/2.
// Il raw handler convive con attachInterrupt() e non passa dal dispatcher in flash.
//
// Frame PS/2 (11 bit, campionati sul fronte di discesa del clock):
//   start(0) | 8 bit dati LSB first | parita' dispari | stop(1)
// Ogni frame viene validato: i byte corrotti vengono scartati invece di diventare
// tasti sbagliati, e il decoder si riallinea su uno start bit valido.

static inline void __not_in_flash_func(ps2_push)(uint8_t value)
{
    uint8_t next = (uint8_t)((rxHead + 1) & PS2_RX_BUFFER_MASK);
    if (next == rxTail) {
        ps2Overflows++;
        return;
    }
    rxBuffer[rxHead] = value;
    __compiler_memory_barrier();
    rxHead = next;
}

static void __not_in_flash_func(ps2_clk_irq_handler)(void)
{
    const uint pin = (uint)ps2ClkPin;
    const uint32_t edgeMask = (uint32_t)GPIO_IRQ_EDGE_FALL << (4u * (pin & 7u));
    io_bank0_irq_ctrl_hw_t *irqCtrl = get_core_irq_ctrl(get_core_num());

    if (!(irqCtrl->ints[pin >> 3] & edgeMask)) {
        return;   // IRQ di un altro GPIO: lo gestisce il dispatcher standard
    }

    // Il dato e' valido per tutta la fase bassa del clock: campionarlo subito,
    // tre volte, a maggioranza (un picco di disturbo sul DATA non cambia il bit)
    const uint32_t dataMask = 1u << (uint)ps2DataPin;
    const uint32_t s1 = sio_hw->gpio_in;
    const uint32_t s2 = sio_hw->gpio_in;
    const uint32_t s3 = sio_hw->gpio_in;
    const uint8_t bit = (((s1 & dataMask) ? 1 : 0) + ((s2 & dataMask) ? 1 : 0) + ((s3 & dataMask) ? 1 : 0)) >= 2 ? 1u : 0u;
    const bool clockStillLow = !(s3 & (1u << pin));
    io_bank0_hw->intr[pin >> 3] = edgeMask;   // ack del fronte (W1C)

    if (external_isr_counter) {
        (*external_isr_counter)++;
    }

    const uint32_t now = time_us_32();

    // Glitch: clock gia' risalito, oppure fronte troppo vicino al precedente
    if (!clockStillLow || (rxBitCount != 0 && (uint32_t)(now - rxLastEdgeUs) < PS2_MIN_EDGE_US)) {
        ps2Glitches++;
        return;
    }
    if (rxBitCount != 0 && (uint32_t)(now - rxLastEdgeUs) > PS2_BIT_TIMEOUT_US) {
        ps2FrameErrors++;          // frame troncato: riparti da capo
        rxBitCount = 0;
    }
    rxLastEdgeUs = now;

    if (rxBitCount == 0) {
        // Attesa start bit: un '1' qui significa che siamo fuori sincronia, ignoralo
        if (bit == 0) {
            rxData = 0;
            rxParity = 0;
            rxBitCount = 1;
        }
        return;
    }

    if (rxBitCount <= 8) {
        rxData |= (uint8_t)(bit << (rxBitCount - 1));
        rxParity ^= bit;
        rxBitCount++;
        return;
    }

    if (rxBitCount == 9) {
        rxParity ^= bit;           // con parita' dispari il totale di '1' deve essere dispari
        rxBitCount++;
        return;
    }

    // rxBitCount == 10: stop bit
    if (bit == 1 && rxParity == 1) {
        ps2_push(rxData);
    } else {
        ps2FrameErrors++;
    }
    rxBitCount = 0;
}

bool PS2_getScanCode(uint8_t *code)
{
    uint8_t t = rxTail;
    if (t == rxHead) {
        return false;
    }
    __compiler_memory_barrier();
    *code = rxBuffer[t];
    rxTail = (uint8_t)((t + 1) & PS2_RX_BUFFER_MASK);
    return true;
}

// Compatibilita': 0 = nessun dato (lo scancode 0x00 di overrun non e' distinguibile)
uint8_t get_scan_code(void)
{
    uint8_t c;
    return PS2_getScanCode(&c) ? c : 0;
}

void PS2_flush(void)
{
    rxTail = rxHead;
}

uint32_t PS2_getFrameErrors(void)
{
    return ps2FrameErrors;
}

uint32_t PS2_getOverflows(void)
{
    return ps2Overflows;
}

uint32_t PS2_getGlitches(void)
{
    return ps2Glitches;
}

char get_iso8859_code(void)
{
    static uint8_t state = 0;
    uint8_t s;
    char c;

    while (1)
    {
        s = get_scan_code();
        if (!s)
            return 0;
        if (s == 0xF0)
        {
            state |= BREAK;
        }
        else if (s == 0xE0)
        {
            state |= MODIFIER;
        }
        else
        {
            if (state & BREAK)
            {
                if (s == 0x12)
                {
                    state &= ~SHIFT_L;
                }
                else if (s == 0x59)
                {
                    state &= ~SHIFT_R;
                }
                else if (s == 0x11 && (state & MODIFIER))
                {
                    state &= ~ALTGR;
                }
                state &= ~(BREAK | MODIFIER);
                continue;
            }
            if (s == 0x12)
            {
                state |= SHIFT_L;
                continue;
            }
            else if (s == 0x59)
            {
                state |= SHIFT_R;
                continue;
            }
            else if (s == 0x11 && (state & MODIFIER))
            {
                state |= ALTGR;
            }
            c = 0;
            if (state & MODIFIER)
            {
                switch (s)
                {
                case 0x70:
                    c = PS2_INSERT;
                    break;
                case 0x6C:
                    c = PS2_HOME;
                    break;
                case 0x7D:
                    c = PS2_PAGEUP;
                    break;
                case 0x71:
                    c = PS2_DELETE;
                    break;
                case 0x69:
                    c = PS2_END;
                    break;
                case 0x7A:
                    c = PS2_PAGEDOWN;
                    break;
                case 0x75:
                    c = PS2_UPARROW;
                    break;
                case 0x6B:
                    c = PS2_LEFTARROW;
                    break;
                case 0x72:
                    c = PS2_DOWNARROW;
                    break;
                case 0x74:
                    c = PS2_RIGHTARROW;
                    break;
                case 0x4A:
                    c = '/';
                    break;
                case 0x5A:
                    c = PS2_ENTER;
                    break;
                default:
                    break;
                }
            }
            else if ((state & ALTGR) && keymap->uses_altgr)
            {
                if (s < PS2_KEYMAP_SIZE)
                    c = keymap->altgr[s];
            }
            else if (state & (SHIFT_L | SHIFT_R))
            {
                if (s < PS2_KEYMAP_SIZE)
                    c = keymap->shift[s];
            }
            else
            {
                if (s < PS2_KEYMAP_SIZE)
                    c = keymap->noshift[s];
            }
            state &= ~(BREAK | MODIFIER);
            if (c)
                return c;
        }
    }
}

uint8_t PS2_keyAvailable(void)
{
    if (CharBuffer || UTF8next)
        return 1;
    CharBuffer = get_iso8859_code();
    if (CharBuffer)
        return 1;
    return 0;
}

int PS2_readKey()
{
    uint8_t result;

    result = UTF8next;
    if (result)
    {
        UTF8next = 0;
    }
    else
    {
        result = CharBuffer;
        if (result)
        {
            CharBuffer = 0;
        }
        else
        {
            result = get_iso8859_code();
        }
        if (result >= 128)
        {
            UTF8next = (result & 0x3F) | 0x80;
            result = ((result >> 6) & 0x1F) | 0xC0;
        }
    }
    if (!result)
        return -1;
    return result;
}

void PS2_init(int d, int c)
{
    // Re-init: ferma l'IRQ prima di toccare pin e stato del decoder
    if (ps2_initialized) {
        gpio_set_irq_enabled((uint)ps2ClkPin, GPIO_IRQ_EDGE_FALL, false);
    }

    ps2DataPin = d;
    ps2ClkPin = c;

    gpio_init(ps2DataPin);
    gpio_set_dir(ps2DataPin, GPIO_IN);
    gpio_set_pulls(ps2DataPin, true, false);
    gpio_set_input_hysteresis_enabled(ps2DataPin, true);   // Schmitt trigger

    gpio_init(ps2ClkPin);
    gpio_set_dir(ps2ClkPin, GPIO_IN);
    gpio_set_pulls(ps2ClkPin, true, false);
    gpio_set_input_hysteresis_enabled(ps2ClkPin, true);

    // Decoder e buffer puliti (IRQ del clock disabilitato)
    rxBitCount = 0;
    rxData = 0;
    rxParity = 0;
    rxLastEdgeUs = time_us_32();
    rxTail = rxHead;

    // Raw handler installato UNA sola volta (il pico-sdk va in hard_assert se ripetuto)
    if (ps2HandlerPin != ps2ClkPin) {
        if (ps2HandlerPin >= 0) {
            gpio_remove_raw_irq_handler_masked(1u << ps2HandlerPin, ps2_clk_irq_handler);
        }
        gpio_add_raw_irq_handler_with_order_priority((uint)ps2ClkPin, ps2_clk_irq_handler,
                                                     PICO_SHARED_IRQ_HANDLER_HIGHEST_ORDER_PRIORITY);
        ps2HandlerPin = ps2ClkPin;
    }

    irq_set_priority(IO_IRQ_BANK0, PS2_GPIO_IRQ_PRIORITY);
    gpio_set_irq_enabled((uint)ps2ClkPin, GPIO_IRQ_EDGE_FALL, true);   // azzera anche i fronti pendenti
    irq_set_enabled(IO_IRQ_BANK0, true);

    ps2_initialized = true;
}

void PS2_selectKeyMap(PS2Keymap_t *km)
{
    keymap = km;
}
