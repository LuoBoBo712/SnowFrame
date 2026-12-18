#pragma once
#include <stddef.h>
#include <stdint.h>
#include "driver/i2c_master.h"

// init() is called once by the board. All other functions are serialized
// by the playback task. Only an explicit Play action may start a stream.
namespace audio_out {
void init(i2c_master_bus_handle_t bus);
bool start(int sampleRate,int volume);
// Interleaved L/R signed 16-bit PCM. One frame consists of two samples.
bool write(const int16_t* stereo,size_t frames);
void volume(int percent);
void stop();
}
