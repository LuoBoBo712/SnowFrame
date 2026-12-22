#pragma once
#include <stdint.h>
namespace music {
constexpr int maxTracks=96;
enum class Mode { Once, RepeatOne, RepeatAll, Shuffle };
enum class State { Scanning, NoCard, Empty, Ready, Playing, Paused, Error };
enum class Command { PlayPause, Next, Previous, Volume, Stop, Rescan, Seek, SetMode, Select };
struct Entry {
    char title[128]{};
    char format[12]{};
};
struct Status {
    State state=State::Scanning;
    int index=0, count=0, elapsed=0, duration=0, volume=12;
    char title[128]{};
    char format[12]{};
    unsigned seekSerial=0; // Progress bar acknowledgement, including same-second jumps.
    Mode mode=Mode::Once;
    unsigned revision=0;
};
void init();
void requestSeekCheck(); // Fixed, silent FLAC probe, only while idle.
void requestLookup(uint32_t hash);
Status status();
// The caller supplies the catalogue revision it displayed, so an old
// touch cannot select a different file after the TF card is rescanned.
bool entry(int index,unsigned revision,Entry& out);
void select(int index,unsigned revision);
// Seek accepts a track fraction in thousandths (0..1000).
void post(Command action,int value=0);
}
