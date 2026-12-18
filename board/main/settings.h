#pragma once
#include "frame.h"
namespace prefs {
void init(bool nvsOK);
// Sensor task only. Feed every tick, including silent/release ticks.
enum class Action {None, Tap, Center, Open};
bool touching();
void cancelTouch();
bool canPreview();
bool poll(unsigned now);
void clockShown(bool shown);
void sample(unsigned now,bool valid,bool active,bool multi,int x,int y);
Action action();
// Renderer core only. Call service before brightness and revision.
void service();
bool visible();
unsigned revision();
int brightness(int automatic);
// Parallel read-only. Call on a blank strip while visible, otherwise only
// after the clock panel. The latter invocation adds the settings button.
void paint(snow::Pixel* p,int x,int width);
}
