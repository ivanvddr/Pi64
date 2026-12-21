#include "JoystickRouter.h"
#include "VideoCore.h"
#include "configs.h"

volatile uint8_t g_joyPort = JOY_PORT_DEFAULT;
volatile bool    g_portSwitchRequested = false;
static uint32_t  lastSwitchMs = 0;

void portSwitchISR() {
  uint32_t now = millis();
  if (now - lastSwitchMs < JOY_PORT_SWITCH_DEBOUNCE_MS) return;
  lastSwitchMs = now;
  g_portSwitchRequested = true;
}

void joyPortService() {
  if (!g_portSwitchRequested) return;
  g_portSwitchRequested = false;
  g_joyPort = (g_joyPort == 1) ? 2 : 1;
  char b[32];
  snprintf(b, sizeof(b), "JOYSTICK ON PORT %u", (unsigned)g_joyPort);
  uiPostMessage(b, JOY_MSG_DURATION_MS);
}
