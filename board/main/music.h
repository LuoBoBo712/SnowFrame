#pragma once
#include <stdint.h>
namespace music {
enum class State { Scanning, NoCard, Empty, Ready, Playing, Paused, Error };
enum class Command { PlayPause, Next, Previous, Volume, Stop, Rescan };
struct Status {
    State state=State::Scanning;
    int index=0, count=0, elapsed=0, duration=0, volume=12;
    char title[128]{};
    char format[12]{};
};
void init();
void requestLookup(uint32_t hash);
Status status();
void post(Command action,int value=0);
}
