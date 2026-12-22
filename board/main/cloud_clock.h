#pragma once
namespace gallery {
// The cloud field has a 32768 s period. At 512 ticks/s every phase fits in
// the 24 significant bits of a float, including the last tick before wrap.
class CloudClock {
    static constexpr unsigned rate=512, mask=32768*rate-1;
    unsigned phase;
public:
    explicit constexpr CloudClock(unsigned seed):phase(seed&mask){}
    float seconds(unsigned long long monotonicUs)const{
        const unsigned ticks=unsigned(monotonicUs*rate/1000000u);
        return float((phase+ticks)&mask)/rate;
    }
    // Only the idle redraw request is quantized. Motion, lighting and UI
    // redraws consume the full current phase, even when running on battery.
    static int idleKey(int eighths,bool external){
        return external?eighths:eighths/2;
    }
};
}
