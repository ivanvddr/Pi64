/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
// Drive 1541 virtuale in sola lettura (device 8) per immagini .d64.
//
// Non emula il bus IEC bit per bit: la CPU (cpu.cpp) intercetta le otto routine seriali
// del KERNAL (LISTEN, TALK, SECOND, TKSA, CIOUT, ACPTR, UNLSN, UNTLK) e le inoltra qui.
// Il resto lo fa il KERNAL originale: LOAD, VERIFY, OPEN, INPUT#, GET#, CLOSE, i messaggi
// "SEARCHING FOR" / "LOADING", il canale errori (OPEN 15,8,15).
//
// Questo file non dipende da Arduino: si compila e si prova anche su PC.
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifndef DISK_DEVICE
#define DISK_DEVICE 8
#endif

// Bit dello status KERNAL ($90) che le routine possono restituire
#define IEC_ST_TIMEOUT_READ  0x02
#define IEC_ST_EOI           0x40
#define IEC_ST_NOT_PRESENT   0x80

// Lettura di 'len' byte (<=256) dall'immagine a partire da 'offset'
typedef bool (*D64ReadFn)(void* ctx, uint32_t offset, uint8_t* dst, uint16_t len);

class D64Drive {
public:
  D64Drive();
  void reset();                                         // nessun disco, canali chiusi
  bool mount(D64ReadFn fn, void* ctx, uint32_t fileSize);
  void unmount();
  bool mounted() const { return _mounted; }

  // --- Livello KERNAL: ogni funzione restituisce i bit da mettere in OR nello status ($90)
  uint8_t listen(uint8_t dev);
  uint8_t talk(uint8_t dev);
  uint8_t second(uint8_t sa);        // sa completo: $F0|ch = open, $E0|ch = close, $60|ch = dati
  uint8_t tksa(uint8_t sa);          // $60|ch
  void    ciout(uint8_t b);
  uint8_t acptr(uint8_t& b);         // b = byte letto
  void    unlsn();
  void    untlk();

private:
  enum { MAX_SLOTS = 3 };
  struct Slot {
    bool     used;
    uint8_t  kind;                   // 1 = file, 2 = directory
    uint16_t pos, end;               // file: prossimo byte / fine dati nel settore
    uint8_t  nextT, nextS;
    uint16_t sectors;                // protezione contro catene circolari
    // directory
    uint8_t  phase, dirT, dirS, idx, dirCount, patLen;
    uint8_t  pat[17];
    uint16_t freeBlocks;
    uint8_t  hdrName[16], hdrId[2], hdrDos[2];
    uint8_t  line[40];
    uint8_t  lineLen, linePos;
    uint8_t  buf[256];
  };

  bool     _mounted;
  D64ReadFn _fn;
  void*    _ctx;
  uint32_t _size;
  uint8_t  _tracks;
  uint16_t _trackStart[45];

  bool     _listening, _talking;
  uint8_t  _lmode, _lch, _talkCh;
  uint8_t  _nameBuf[48];
  uint8_t  _nameLen;

  int8_t   _chSlot[16];
  Slot     _slots[MAX_SLOTS];

  uint8_t  _errCode, _errT, _errS;
  char     _errBuf[48];
  uint8_t  _errLen, _errPos;
  bool     _errBuilt;

  bool    readSector(uint8_t t, uint8_t s, uint8_t* buf);
  void    setErr(uint8_t code, uint8_t t = 0, uint8_t s = 0);
  uint8_t errRead(uint8_t& b);
  int8_t  allocSlot();
  void    closeChannel(uint8_t ch);
  void    closeAll();
  void    openChannel(uint8_t ch, const uint8_t* name, uint8_t len);
  bool    openDir(int8_t si, const uint8_t* pat, uint8_t plen);
  void    dirFill(Slot& s);
  bool    findEntry(Slot& s, const uint8_t* pat, uint8_t plen, uint8_t* entry);
  bool    loadNext(Slot& s);
  void    command(const uint8_t* c, uint8_t len);
};

extern D64Drive g_d64;
