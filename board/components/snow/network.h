#pragma once
#include "panel.h"
#ifdef ESP_PLATFORM
#include "esp_err.h"
namespace snow {
// First IP starts SNTP. With no local Windy key, use public Open-Meteo.
esp_err_t startServices(const char *key=nullptr,bool locate=true);
void stationReady(bool online);
// Stop accepting weather work. False until the in-flight request is drained.
bool pauseServices();
bool cacheHangzhou(const char *json,int size);
struct Snapshot {Weather weather;Sync sync;unsigned revision;};
Snapshot services();
}
#endif
