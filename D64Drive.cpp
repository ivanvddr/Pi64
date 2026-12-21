/*
 * Questo file fa parte del progetto Pi64.
 *
 * Copyright (C) 2025 Ivan Vettori
 *
 * Questo file è opera originale dell'autore e viene rilasciato
 * sotto licenza GNU General Public License v3.0.
 */
#include "D64Drive.h"
#include <string.h>
#include <stdio.h>

D64Drive g_d64;

enum { K_FILE = 1, K_DIR = 2 };
enum { L_NONE = 0, L_OPEN, L_DATA };

static inline uint8_t sectorsInTrack(uint8_t t) {
  if (t <= 17) return 21;
  if (t <= 24) return 19;
  if (t <= 30) return 18;
  return 17;
}

// Pattern CBM DOS: '*' = tutto il resto, '?' = un carattere qualsiasi. Il nome e' lungo 16 caratteri riempiti con $A0.
static bool matchName(const uint8_t* pat, uint8_t plen, const uint8_t* nm) {
  int nlen = 16;
  while (nlen > 0 && nm[nlen - 1] == 0xA0) nlen--;
  int j = 0;
  for (uint8_t i = 0; i < plen; i++) {
    uint8_t p = pat[i];
    if (p == '*') return true;
    if (j >= nlen) return false;
    if (p != '?' && p != nm[j]) return false;
    j++;
  }
  return j == nlen;
}

D64Drive::D64Drive() { _mounted = false; _fn = nullptr; _ctx = nullptr; reset(); }

void D64Drive::reset() {
  closeAll();
  _listening = _talking = false;
  _lmode = L_NONE; _lch = 0; _talkCh = 0; _nameLen = 0;
  setErr(0);
}

bool D64Drive::mount(D64ReadFn fn, void* ctx, uint32_t size) {
  unmount();
  uint8_t tracks = 0;
  switch (size) {
    case 174848: case 175531: tracks = 35; break;
    case 196608: case 197376: tracks = 40; break;
    case 205312: case 206114: tracks = 42; break;
    default: return false;
  }
  _fn = fn; _ctx = ctx; _size = size; _tracks = tracks;
  _trackStart[1] = 0;
  for (uint8_t t = 1; t <= tracks; t++) _trackStart[t + 1] = _trackStart[t] + sectorsInTrack(t);
  uint8_t bam[256];
  if (!readSector(18, 0, bam)) { _fn = nullptr; return false; }
  _mounted = true;
  reset();
  return true;
}

void D64Drive::unmount() {
  closeAll();
  _mounted = false;
  _listening = _talking = false;
  _lmode = L_NONE;
}

bool D64Drive::readSector(uint8_t t, uint8_t s, uint8_t* buf) {
  if (!_fn || t < 1 || t > _tracks || s >= sectorsInTrack(t)) return false;
  uint32_t off = (uint32_t)(_trackStart[t] + s) * 256u;
  if (off + 256u > _size) return false;
  return _fn(_ctx, off, buf, 256);
}

// ----------------------------------------------------------------------------------------------
// Canale errori
// ----------------------------------------------------------------------------------------------
void D64Drive::setErr(uint8_t code, uint8_t t, uint8_t s) {
  _errCode = code; _errT = t; _errS = s; _errBuilt = false; _errPos = _errLen = 0;
}

uint8_t D64Drive::errRead(uint8_t& b) {
  if (!_errBuilt) {
    const char* msg;
    switch (_errCode) {
      case 0:  msg = " OK"; break;
      case 21: msg = "READ ERROR"; break;
      case 26: msg = "WRITE PROTECT ON"; break;
      case 31: msg = "SYNTAX ERROR"; break;
      case 34: msg = "SYNTAX ERROR"; break;
      case 62: msg = "FILE NOT FOUND"; break;
      case 70: msg = "NO CHANNEL"; break;
      case 73: msg = "CBM DOS V2.6 1541"; break;
      default: msg = "UNKNOWN ERROR"; break;
    }
    int n = snprintf(_errBuf, sizeof(_errBuf), "%02u,%s,%02u,%02u\r", _errCode, msg, _errT, _errS);
    _errLen = (uint8_t)n; _errPos = 0; _errBuilt = true;
  }
  b = (uint8_t)_errBuf[_errPos++];
  if (_errPos >= _errLen) {            // ultimo carattere (CR): EOI, poi l'errore torna "00, OK"
    setErr(0);
    return IEC_ST_EOI;
  }
  return 0;
}

// ----------------------------------------------------------------------------------------------
// Canali
// ----------------------------------------------------------------------------------------------
int8_t D64Drive::allocSlot() {
  for (int i = 0; i < MAX_SLOTS; i++) if (!_slots[i].used) { memset(&_slots[i], 0, sizeof(Slot) - 256); _slots[i].used = true; return (int8_t)i; }
  return -1;
}

void D64Drive::closeChannel(uint8_t ch) {
  if (ch < 16 && _chSlot[ch] >= 0) { _slots[_chSlot[ch]].used = false; _chSlot[ch] = -1; }
}

void D64Drive::closeAll() {
  for (int i = 0; i < 16; i++) _chSlot[i] = -1;
  for (int i = 0; i < MAX_SLOTS; i++) _slots[i].used = false;
}

bool D64Drive::loadNext(Slot& s) {
  if (s.nextT == 0 || ++s.sectors > 800) return false;
  if (!readSector(s.nextT, s.nextS, s.buf)) { setErr(21, s.nextT, s.nextS); return false; }
  s.nextT = s.buf[0]; s.nextS = s.buf[1];
  s.pos = 2;
  if (s.nextT == 0) s.end = (s.nextS < 2) ? 2 : (uint16_t)s.nextS + 1;   // ultimo settore: dati fino all'indice nextS
  else              s.end = 256;
  return true;
}

// Cerca nella directory la prima voce che corrisponde. 'entry' riceve i 32 byte. Usa s.buf come buffer.
bool D64Drive::findEntry(Slot& s, const uint8_t* pat, uint8_t plen, uint8_t* entry) {
  if (!readSector(18, 0, s.buf)) return false;
  uint8_t t = s.buf[0], sec = s.buf[1];
  if (t < 1 || t > _tracks) { t = 18; sec = 1; }
  for (int guard = 0; t != 0 && guard < 64; guard++) {
    if (!readSector(t, sec, s.buf)) return false;
    for (int i = 0; i < 8; i++) {
      const uint8_t* e = s.buf + i * 32;
      uint8_t type = e[2];
      if ((type & 0x0F) == 0) continue;                    // scratched o DEL: non apribili
      if (!matchName(pat, plen, e + 5)) continue;
      memcpy(entry, e, 32);
      return true;
    }
    t = s.buf[0]; sec = s.buf[1];
  }
  return false;
}

bool D64Drive::openDir(int8_t si, const uint8_t* pat, uint8_t plen) {
  Slot& s = _slots[si];
  s.kind = K_DIR;
  if (!readSector(18, 0, s.buf)) return false;
  s.dirT = s.buf[0]; s.dirS = s.buf[1];
  if (s.dirT < 1 || s.dirT > _tracks) { s.dirT = 18; s.dirS = 1; }
  memcpy(s.hdrName, s.buf + 0x90, 16);
  s.hdrId[0] = s.buf[0xA2]; s.hdrId[1] = s.buf[0xA3];
  s.hdrDos[0] = s.buf[0xA5]; s.hdrDos[1] = s.buf[0xA6];
  uint16_t fr = 0;                                          // blocchi liberi: tracce 1..35 senza la 18
  for (uint8_t t = 1; t <= 35; t++) if (t != 18) fr += s.buf[4 * t];
  s.freeBlocks = fr;
  if (plen > 16) plen = 16;
  memcpy(s.pat, pat, plen); s.patLen = plen;
  s.phase = 0; s.idx = 8; s.dirCount = 0; s.lineLen = s.linePos = 0;
  dirFill(s);
  return true;
}

// Prepara in s.line la prossima riga del "programma BASIC" della directory
void D64Drive::dirFill(Slot& s) {
  s.linePos = 0; s.lineLen = 0;
  uint8_t* l = s.line;
  uint8_t n = 0;
  for (;;) {
    switch (s.phase) {
      case 0:                                               // indirizzo di caricamento $0401
        l[0] = 0x01; l[1] = 0x04; s.lineLen = 2; s.phase = 1; return;
      case 1:                                               // intestazione: 0 "NOME" ID 2A
        l[n++] = 1; l[n++] = 1; l[n++] = 0; l[n++] = 0; l[n++] = 0x12; l[n++] = '"';
        for (int i = 0; i < 16; i++) l[n++] = s.hdrName[i];
        l[n++] = '"'; l[n++] = ' ';
        l[n++] = s.hdrId[0]; l[n++] = s.hdrId[1]; l[n++] = ' ';
        l[n++] = s.hdrDos[0]; l[n++] = s.hdrDos[1]; l[n++] = 0;
        s.lineLen = n; s.phase = 2; return;
      case 2: {
        for (;;) {
          if (s.idx >= 8) {
            if (s.dirT == 0 || ++s.dirCount > 64 || !readSector(s.dirT, s.dirS, s.buf)) { s.phase = 3; break; }
            s.dirT = s.buf[0]; s.dirS = s.buf[1]; s.idx = 0;
          }
          const uint8_t* e = s.buf + (s.idx++) * 32;
          if (e[2] == 0) continue;
          if (!matchName(s.pat, s.patLen, e + 5)) continue;
          uint16_t blocks = e[30] | (e[31] << 8);
          l[n++] = 1; l[n++] = 1; l[n++] = blocks & 0xFF; l[n++] = blocks >> 8;
          for (int i = blocks < 10 ? 3 : blocks < 100 ? 2 : blocks < 1000 ? 1 : 0; i > 0; i--) l[n++] = ' ';
          l[n++] = '"';
          int len = 0;
          while (len < 16 && e[5 + len] != 0xA0) { l[n++] = e[5 + len]; len++; }
          l[n++] = '"';
          for (int i = len; i < 16; i++) l[n++] = ' ';
          l[n++] = (e[2] & 0x80) ? ' ' : '*';
          static const char* const tn[8] = { "DEL", "SEQ", "PRG", "USR", "REL", "???", "???", "???" };
          const char* tt = tn[e[2] & 7];
          l[n++] = tt[0]; l[n++] = tt[1]; l[n++] = tt[2];
          if (e[2] & 0x40) l[n++] = '<';
          l[n++] = 0;
          s.lineLen = n; return;
        }
        continue;                                           // phase cambiata: rientra nello switch
      }
      case 3: {                                             // "BLOCKS FREE."
        l[n++] = 1; l[n++] = 1; l[n++] = s.freeBlocks & 0xFF; l[n++] = s.freeBlocks >> 8;
        const char* t = "BLOCKS FREE.";
        while (*t) l[n++] = (uint8_t)*t++;
        for (int i = 0; i < 13; i++) l[n++] = ' ';
        l[n++] = 0;
        s.lineLen = n; s.phase = 4; return;
      }
      case 4:                                               // fine programma
        l[0] = 0; l[1] = 0; s.lineLen = 2; s.phase = 5; return;
      default:
        s.lineLen = 0; return;
    }
  }
}

// ----------------------------------------------------------------------------------------------
// OPEN: nome file ricevuto dal KERNAL, ora il canale va aperto
// ----------------------------------------------------------------------------------------------
void D64Drive::openChannel(uint8_t ch, const uint8_t* name, uint8_t len) {
  if (ch == 15) { if (len) command(name, len); return; }
  closeChannel(ch);
  if (len == 0) return;
  setErr(0);

  uint8_t i = 0;
  if (name[0] == '$') {                                     // directory: "$", "$0", "$:PAT", "$0:PAT"
    i = 1;
    if (i < len && name[i] >= '0' && name[i] <= '9') i++;
    if (i < len && name[i] == ':') i++;
    uint8_t e = i;
    while (e < len && name[e] != ',' && name[e] != '=') e++;
    int8_t si = allocSlot();
    if (si < 0) { setErr(70); return; }
    static const uint8_t star = '*';
    bool ok = (e > i) ? openDir(si, name + i, e - i) : openDir(si, &star, 1);
    if (!ok) { _slots[si].used = false; setErr(62); return; }
    _chSlot[ch] = si;
    return;
  }
  if (name[0] == '#') { setErr(70); return; }               // buffer diretti: non supportati

  if (name[i] == '@') i++;
  if (i + 1 < len && name[i] >= '0' && name[i] <= '9' && name[i + 1] == ':') i += 2;
  else if (i < len && name[i] == ':') i++;
  uint8_t e = i;
  while (e < len && name[e] != ',') e++;
  if (e == i) { setErr(34); return; }
  for (uint8_t k = e; k < len; k++)                         // ",W" / ",A": scrittura
    if (name[k] == ',' && k + 1 < len && (name[k + 1] == 'W' || name[k + 1] == 'A')) { setErr(26); return; }

  int8_t si = allocSlot();
  if (si < 0) { setErr(70); return; }
  Slot& s = _slots[si];
  uint8_t entry[32];
  if (!findEntry(s, name + i, e - i, entry)) {
    s.used = false;
    if (_errCode == 0) setErr(62);
    return;
  }
  s.kind = K_FILE;
  s.nextT = entry[3]; s.nextS = entry[4];
  s.sectors = 0; s.pos = s.end = 0;
  if (!loadNext(s)) { s.used = false; if (_errCode == 0) setErr(62); return; }
  _chSlot[ch] = si;
}

void D64Drive::command(const uint8_t* c, uint8_t len) {
  switch (c[0]) {
    case 'I': setErr(0); break;
    case 'U': if (len > 1 && (c[1] == 'I' || c[1] == 'J')) setErr(73); else setErr(31); break;
    case 'S': case 'N': case 'R': case 'C': case 'V': setErr(26); break;   // il disco e' in sola lettura
    default:  setErr(31); break;
  }
}

// ----------------------------------------------------------------------------------------------
// Livello KERNAL
// ----------------------------------------------------------------------------------------------
uint8_t D64Drive::listen(uint8_t dev) {
  if (dev == DISK_DEVICE && _mounted) { _listening = true; _lmode = L_NONE; return 0; }
  _listening = false;
  return IEC_ST_NOT_PRESENT;
}

uint8_t D64Drive::talk(uint8_t dev) {
  if (dev == DISK_DEVICE && _mounted) { _talking = true; return 0; }
  _talking = false;
  return IEC_ST_NOT_PRESENT;
}

uint8_t D64Drive::second(uint8_t sa) {
  if (!_listening) return 0;
  uint8_t cmd = sa & 0xF0, ch = sa & 0x0F;
  if (cmd == 0xF0) {                                        // OPEN
    if (ch == 1) { setErr(26); _listening = false; return IEC_ST_NOT_PRESENT; }   // SAVE: disco in sola lettura
    _lmode = L_OPEN; _lch = ch; _nameLen = 0;
  } else if (cmd == 0xE0) {                                 // CLOSE
    if (ch == 15) closeAll(); else closeChannel(ch);
    _lmode = L_NONE;
  } else if (cmd == 0x60) {                                 // dati / comandi sul canale
    _lmode = L_DATA; _lch = ch; _nameLen = 0;
  }
  return 0;
}

void D64Drive::ciout(uint8_t b) {
  if (!_listening) return;
  if ((_lmode == L_OPEN || (_lmode == L_DATA && _lch == 15)) && _nameLen < sizeof(_nameBuf)) _nameBuf[_nameLen++] = b;
}

void D64Drive::unlsn() {
  if (!_listening) return;
  _listening = false;
  if (_lmode == L_OPEN) openChannel(_lch, _nameBuf, _nameLen);
  else if (_lmode == L_DATA && _lch == 15 && _nameLen) {
    uint8_t n = _nameLen;
    while (n && _nameBuf[n - 1] == 0x0D) n--;               // PRINT# aggiunge il CR
    if (n) command(_nameBuf, n);
  }
  _lmode = L_NONE;
}

uint8_t D64Drive::tksa(uint8_t sa) {
  if (!_talking) return 0;
  _talkCh = sa & 0x0F;
  if (_talkCh == 15 && _errPos >= _errLen) _errBuilt = false;
  return 0;
}

void D64Drive::untlk() { _talking = false; }

uint8_t D64Drive::acptr(uint8_t& b) {
  b = 0;
  if (!_talking) return IEC_ST_TIMEOUT_READ;
  if (_talkCh == 15) return errRead(b);
  int8_t si = _chSlot[_talkCh];
  if (si < 0) return IEC_ST_TIMEOUT_READ;                   // file not found: il KERNAL guarda il bit 1
  Slot& s = _slots[si];
  if (s.kind == K_DIR) {
    if (s.linePos >= s.lineLen) dirFill(s);
    if (s.lineLen == 0) return IEC_ST_EOI | IEC_ST_TIMEOUT_READ;
    b = s.line[s.linePos++];
    if (s.linePos >= s.lineLen) { dirFill(s); if (s.lineLen == 0) return IEC_ST_EOI; }
    return 0;
  }
  if (s.pos >= s.end) return IEC_ST_EOI | IEC_ST_TIMEOUT_READ;
  b = s.buf[s.pos++];
  if (s.pos >= s.end) {
    if (s.nextT == 0) return IEC_ST_EOI;
    if (!loadNext(s) || s.pos >= s.end) return IEC_ST_EOI;
  }
  return 0;
}
