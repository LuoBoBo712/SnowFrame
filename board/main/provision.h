#pragma once
namespace provision {
struct Status {
    bool active, connected, synced;
    char ap[33], code[17];
    int seconds;
};
// All radio and NVS actions run in the background. Display the access code
// only on the physical screen while active. Never log the Status structure.
void init(bool nvsOK);
// Asynchronous. The render task never touches Wi-Fi or waits on TLS.
// Ready is published only after the provisioning task has parked the radio.
void setStandby(bool asleep);
bool standbyReady();
void toggle();
Status status();
}
