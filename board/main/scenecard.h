#pragma once
#include "gallery.h"

namespace scenecard {
// Render thread only. Release follows the last reader and a successful
// rebind to Meili. A new request hands the one free slot to the TF task.
// Even after cancel(), wait for finished() before accessing it again.
void request(int scene);
gallery::Card worldStatus(int scene);
void requestProbe();
void cancel();
bool finished();
void release();
unsigned freePSRAM(); // KiB
// Only the selected, fully verified TF model can have non-null data.
const unsigned char* data();
gallery::Card status();
const unsigned char* closeData();
gallery::Card closeStatus();
// MEILI30 is read directly from the aligned application image.
const unsigned char* meiliData();
gallery::Card meiliStatus();
// The Namcha pack is read-only. Install a matching pack before reboot.
const unsigned char* namchaData();
gallery::Card namchaStatus();
const unsigned char* everestData();
gallery::Card everestStatus();

// Only music's TF worker calls these. When busy, a read-only load needs
// an audio pump on this same task. It must not rescan or remount the card.
void scanned(bool mounted);
void service(bool mounted,bool busy,void (*yieldAudio)()=nullptr);
}
