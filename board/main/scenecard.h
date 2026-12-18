#pragma once
#include "gallery.h"

namespace scenecard {
// Each pointer becomes visible only after a full TF read and SHA-256 check.
// The verified bytes remain immutable until reboot, even across rescans.
const unsigned char* data();
gallery::Card status();
void requestInstall();
const unsigned char* meiliData();
gallery::Card meiliStatus();
void requestMeiliInstall();

// Only music's TF worker calls these. No concurrent mounts or decoder I/O.
void scanned(bool mounted);
void service(bool mounted,bool busy);
}
