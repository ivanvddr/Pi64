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
#include <TFT_eSPI.h>
#include "pico/stdlib.h"
#include "pico/critical_section.h"
#include "configs.h"
#include "vic2.h"
#include "SID.h"
#include "AudioOut.h"
#include "VideoCore.h"
#include "JoystickRouter.h"
#include "VirtualKeyboard.h"
#include "FunduinoJoystick.h"
#include "DiskMenu.h"

extern TFT_eSPI tft;
extern vic2 vic2;
extern SID sid;
extern VirtualKeyboard* virtualKB;
extern FunduinoJoystick* joystick1;
extern volatile bool kbToggleRequested;
extern volatile bool joystickInputDisabled;

volatile uint32_t g_presentUs = 0;

HOT void uiAudioPoll() {
#if SID_ON_CORE1
  audioOut.service(sid);
#endif
}

void uiDelay(uint32_t ms) {
  uint32_t t = millis();
  while (millis() - t < ms) { uiAudioPoll(); sleep_us(100); }
}

static inline void waitTftIdle() { while (tft.dmaBusy()) uiAudioPoll(); }

// ------------------------------------------------------------
// vic2: doppio buffer 4-bit con handshake (core0 scrive, core1 legge).
// Se core1 e' ancora occupato il frame viene scartato (il back resta a core0): niente blocchi.
// ------------------------------------------------------------
void vic2::allocFrameBuffers() {
  for (int i = 0; i < 2; i++) { fb[i] = new uint8_t[BUFFER_SIZE]; memset(fb[i], 0, BUFFER_SIZE); }
  fbBack = 0; fbFront = 1; fbFresh = false; fbBusy = false;
  critical_section_init(&fbLock);
  videoBuffer = fb[fbBack];
}

HOT bool vic2::publishFrame() {              // core0, fine frame
  bool ok = false;
  critical_section_enter_blocking(&fbLock);
  if (!fbBusy && !fbFresh) {
    uint8_t t = fbBack; fbBack = fbFront; fbFront = t; fbFresh = true; ok = true;
  }
  critical_section_exit(&fbLock);
  if (ok) videoBuffer = fb[fbBack];
  return ok;
}

HOT const uint8_t* vic2::acquireFrame() {    // core1
  const uint8_t* r = nullptr;
  critical_section_enter_blocking(&fbLock);
  if (fbFresh) { fbFresh = false; fbBusy = true; r = fb[fbFront]; }
  critical_section_exit(&fbLock);
  return r;
}

HOT void vic2::releaseFrame() {              // core1
  critical_section_enter_blocking(&fbLock);
  fbBusy = false;
  critical_section_exit(&fbLock);
}

// LUT 4bit-pair -> due pixel RGB565 gia' in ordine di memoria (little endian: sx = meta' bassa)
static uint32_t pairLE[256];
static uint16_t stripBuf[2][SCREEN_WIDTH * VIDEO_STRIP_H];   // 2 x 6.4 KB

void vic2::videoCoreInit() {
  for (int i = 0; i < 256; i++) {
    uint16_t hi = c64_palette[i >> 4], lo = c64_palette[i & 15];   // hi = pixel sinistro
    pairLE[i] = ((uint32_t)lo << 16) | hi;
  }
}

// Conversione a strip + DMA in pipeline; durante le attese si serve l'audio.
HOT void vic2::presentFrame(const uint8_t* src) {
  const int rowBytes = SCREEN_WIDTH >> 1;
  const int strips = SCREEN_HEIGHT / VIDEO_STRIP_H;
  for (int s = 0; s < strips; s++) {
    uint32_t* d = (uint32_t*)stripBuf[s & 1];
    const uint8_t* p = src + s * VIDEO_STRIP_H * rowBytes;
    for (int n = VIDEO_STRIP_H * rowBytes; n > 0; n -= 8, p += 8, d += 8) {
      d[0] = pairLE[p[0]]; d[1] = pairLE[p[1]]; d[2] = pairLE[p[2]]; d[3] = pairLE[p[3]];
      d[4] = pairLE[p[4]]; d[5] = pairLE[p[5]]; d[6] = pairLE[p[6]]; d[7] = pairLE[p[7]];
    }
    while (tft->dmaBusy()) uiAudioPoll();             // strip s-1 finita
    tft->pushImageDMA(0, s * VIDEO_STRIP_H, SCREEN_WIDTH, VIDEO_STRIP_H, stripBuf[s & 1]);
    uiAudioPoll();
  }
}

// ------------------------------------------------------------
// OSD / UI (solo core1 tocca il TFT)
// ------------------------------------------------------------
static critical_section_t msgLock;
static char     msgText[32];
static uint32_t msgUntil = 0, msgSeq = 0, msgShownSeq = 0;
static bool     msgOnScreen = false;

void uiPostMessage(const char* text, uint32_t durationMs) {
  critical_section_enter_blocking(&msgLock);
  strncpy(msgText, text, sizeof(msgText) - 1); msgText[sizeof(msgText) - 1] = 0;
  msgUntil = millis() + durationMs; msgSeq++;
  critical_section_exit(&msgLock);
}

static void osdService() {
  const int Y0 = SCREEN_HEIGHT;                 // banda sotto l'immagine C64 (y>=200)
  bool kbVisible = virtualKB && virtualKB->isVisible();
  if (kbVisible) { msgOnScreen = false; return; }

  char local[32]; uint32_t until, seq;
  critical_section_enter_blocking(&msgLock);
  memcpy(local, msgText, sizeof(local)); until = msgUntil; seq = msgSeq;
  critical_section_exit(&msgLock);

  bool active = seq != 0 && (int32_t)(until - millis()) > 0;
  if (active && (seq != msgShownSeq || !msgOnScreen)) {
    waitTftIdle();
    tft.fillRect(0, Y0 + 14, 240, 26, TFT_BLACK);
    tft.setTextColor(TFT_YELLOW, TFT_BLACK);
    tft.setTextDatum(BL_DATUM);
    tft.setTextSize(2);
    tft.drawString(local, 4, 238, 1);                // font 1 (sempre presente), in basso a sinistra
    tft.setTextSize(1);
    msgShownSeq = seq; msgOnScreen = true;
  } else if (!active && msgOnScreen) {
    waitTftIdle();
    tft.fillRect(0, Y0 + 14, 240, 26, TFT_BLACK);
    msgOnScreen = false;
  }
}

static void keyboardUiService() {
  if (kbToggleRequested) {
    kbToggleRequested = false;
    if (virtualKB) {
      waitTftIdle();
      if (virtualKB->isVisible()) { virtualKB->hide(); joystickInputDisabled = false; msgOnScreen = false; }
      else                        { virtualKB->show(); joystickInputDisabled = true; }
    }
  }
  if (virtualKB && virtualKB->isVisible() && joystick1) {
    waitTftIdle();
    virtualKB->update(joystick1->read());
  }
}

// ------------------------------------------------------------
// Entry core1
// ------------------------------------------------------------
void video_core1_entry() {
  critical_section_init(&msgLock);
  vic2.videoCoreInit();
#if SID_ON_CORE1
  audioOut.begin();                              // l'IRQ DMA dell'I2S gira su questo core
#endif
  uint32_t nextUi = time_us_32();
  for (;;) {
    uiAudioPoll();
    if ((int32_t)(time_us_32() - nextUi) >= 0) {   // UI ogni ~2 ms
      nextUi = time_us_32() + 2000;
      keyboardUiService();
      osdService();
      diskMenuService();                           // BASIC: popup per scegliere il disco D64
    }
    if (diskMenuIsOpen()) { sleep_us(500); continue; }   // lo schermo e' del menu: niente frame C64
    const uint8_t* f = vic2.acquireFrame();
    if (!f) { sleep_us(100); continue; }
    uint32_t t0 = time_us_32();
    vic2.presentFrame(f);
    vic2.releaseFrame();
    uint32_t dt = time_us_32() - t0;
    g_presentUs = g_presentUs ? (g_presentUs * 7 + dt) / 8 : dt;
  }
}
