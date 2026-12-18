#pragma once
// Core0: emulazione + audio sincrono
void emuPrepare();   // da C64setup(initAll): reset/begin del SID
void emuLoop();      // non ritorna; avvia core1 video al primo giro
