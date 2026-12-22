#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace m4a {
// Zero-initializable, non-owning reader for ordinary unfragmented MP4.
// The caller owns the seekable file and the destination access-unit buffer.
struct Reader {
    unsigned rate,channels;
    uint64_t frames;             // PCM samples per channel before gapless edits
    unsigned objectType,ascSize;
    uint8_t asc[64];             // AudioSpecificConfig (no descriptor header)
    bool open(FILE* file);
    // Absolute AAC-LC access unit. Re-seek or close the reader on failure.
    bool seek(uint32_t au,bool (*cancelled)()=nullptr);
    size_t read(uint8_t* out,size_t capacity); // one raw AAC AU, 0 on end/error
    void close();                // does not fclose()

    // Internal state. No heap allocation and no track-length-sized arrays.
    struct Table {uint64_t pos; uint32_t count,index,loaded;};
    FILE* source;
    uint64_t length,mediaStart,mediaEnd,cursor;
    uint32_t fixedSize,sample,chunk,remaining,perChunk,nextChange,run,description;
    unsigned offsetWidth;
    Table sizes,offsets,runs;
    uint8_t sizeBuffer[1024],offsetBuffer[512],runBuffer[192];
};
}
