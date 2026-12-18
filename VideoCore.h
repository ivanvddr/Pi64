#pragma once
#include <Arduino.h>
// Core1: presentazione video + UI (tastiera virtuale, OSD) + (se SID_ON_CORE1) sintesi audio.
// Unico proprietario del TFT dopo l'avvio.
void video_core1_entry();
void uiPostMessage(const char* text, uint32_t durationMs);   // thread-safe, da core0
void uiAudioPoll();                                          // da chiamare durante attese lunghe su core1
void uiDelay(uint32_t ms);                                   // delay() che continua a servire l'audio
extern volatile uint32_t g_presentUs;                        // EMA durata present (core1 -> core0)
