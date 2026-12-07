#pragma once

#include <stddef.h>

bool wifiConfigLoad(char* ssid, size_t ssidCap, char* pass, size_t passCap);
bool wifiConfigSave(const char* ssid, const char* pass);
void wifiConfigClear();
bool wifiConfigHasSsid();

bool wifiServerUrlLoad(char* url, size_t cap);
bool wifiServerUrlSave(const char* url);
bool wifiServerUrlConfigured();

bool wifiPortalIsActive();
void wifiPortalStart();
void wifiPortalStop(bool reconnectSta = true);
// Returns true on the tick the portal exits so callers can redraw the radar screen.
bool wifiPortalLoop();

void wifiPortalPrintStatus();
bool wifiPortalSetFromHex(const char* hexSsid, const char* hexPass);
void wifiPortalPrintServerUrl();
bool wifiPortalSetServerFromHex(const char* hexUrl);
