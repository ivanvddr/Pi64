#pragma once
#include <Arduino.h>
#include "configs.h"

// Decide, a ogni confine di frame emulato, se il frame appena finito va presentato.
// Garantisce sempre FRAMESKIP_MIN <= skip <= FRAMESKIP_MAX.
class FramePacer {
public:
  // fill: frame audio in coda; presentUs: durata media di una presentazione su core1.
  // Ritorna true se il PROSSIMO frame emulato verra' pubblicato.
  bool onFrameBoundary(uint32_t fill, uint32_t presentUs) {
    // 1) skip minimo imposto dal costo di presentazione su core1 (+10% margine)
    uint8_t need = 0;
    if (presentUs) {
      uint32_t p = presentUs + presentUs / 10;
      uint32_t n = (p + FRAME_US - 1) / FRAME_US;       // frame emulati necessari per 1 present
      need = n ? (uint8_t)(n - 1) : 0;
    }
    uint8_t floorSkip = need < FRAMESKIP_MIN ? FRAMESKIP_MIN : need;
    if (floorSkip > FRAMESKIP_MAX) floorSkip = FRAMESKIP_MAX;

    // 2) pressione da ritardo di core0 (utile solo se i frame saltati costano meno)
    if (fill < AUDIO_LOW_FRAMES) { _late++; _ok = 0; } else { _ok++; _late = 0; }
#if FRAMESKIP_SKIP_PIXELS
    if (_late >= 2 && _skip < FRAMESKIP_MAX) { _skip++; _late = 0; }
#endif
    // 3) rientro lento (1 s di calma) per evitare oscillazioni
    if (_ok >= 50 && _skip > floorSkip) { _skip--; _ok = 0; }

    if (_skip < floorSkip) _skip = floorSkip;
    if (_skip > FRAMESKIP_MAX) _skip = FRAMESKIP_MAX;
    if (_skip < FRAMESKIP_MIN) _skip = FRAMESKIP_MIN;

    // 4) decisione: pubblica quando i saltati consecutivi raggiungono _skip (mai > MAX)
    if (_sinceLast >= _skip || _sinceLast >= FRAMESKIP_MAX) { _sinceLast = 0; return true; }
    _sinceLast++;
    return false;
  }
  uint8_t skipLevel() const { return _skip; }
private:
  uint8_t _skip = FRAMESKIP_MIN, _sinceLast = 0;
  uint16_t _late = 0, _ok = 0;
};
