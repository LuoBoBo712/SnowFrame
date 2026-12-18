"""Exercise the production TF loader on private temporary host files.

Run with no arguments to require both real scene packs. --fixture replaces
only the Meili pack and header with a deterministic, non-deployable sample
inside the test directory. Neither mode opens a serial port or actual card.
"""
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import hashlib
import os
import shutil
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--fixture', action='store_true')
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
main = root / 'board/main'
home = Path.home()
idf = Path(os.getenv('IDF_PATH',home / '.platformio/packages/framework-espidf'))
tls = idf / 'components/mbedtls/mbedtls'
zig = os.getenv('ZIG') or shutil.which('zig') or 'zig'

heap = r"""
#include <cstdlib>
static bool noSpace=false;
static unsigned live=0;
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static void* heap_caps_aligned_alloc(unsigned,unsigned n,int){
    if(noSpace)return nullptr;
    void* p=malloc(n);
    if(p)live++;
    return p;
}
static void heap_caps_free(void* p){
    if(p)live--;
    free(p);
}
static unsigned heap_caps_get_free_size(int){return 0;}
static unsigned heap_caps_get_largest_free_block(int){return 0;}
"""

runner = r"""
#include <cassert>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>
#include "wide_meta.h"
#include "meili_meta.h"
#if defined(_WIN32)
#include <io.h>
#define fsync _commit
#endif
static unsigned char source[wideSize],second[meiliSize];
static auto* const installStart=source;
static auto* const installEnd=source+sizeof source;
static auto* const installMeiliStart=second;
static auto* const installMeiliEnd=second+sizeof second;
static bool writeFails=false;
static unsigned writes=0;
static ssize_t testWrite(int fd,const void* src,size_t size){
    ++writes;
    return write(fd,src,writeFails?size-1:size);
}
#define write testWrite
#include "scenecard.cpp"
#undef write
static void save(const char* name,const void* p,size_t n){
    FILE* f=fopen(name,"wb");assert(f);
    assert(fwrite(p,1,n,f)==n && !fclose(f));
}
static void readPack(const char* name,void* p,size_t n){
    FILE* f=fopen(name,"rb");assert(f);
    assert(fread(p,1,n,f)==n && fgetc(f)==EOF && !fclose(f));
}
static bool matches(const char* name,const void* p,size_t n){
    FILE* f=fopen(name,"rb");
    if(!f)return false;
    auto* v=(unsigned char*)malloc(n);
    assert(v);
    bool ok=fread(v,1,n,f)==n && fgetc(f)==EOF && !memcmp(v,p,n);
    free(v);
    assert(!fclose(f));
    return ok;
}
static void addByte(const char* name){
    FILE* f=fopen(name,"ab");assert(f);
    assert(fputc(1,f)==1 && !fclose(f));
}
int main(int argc,char**){
    using namespace scenecard;
    using gallery::Card;
#if defined(_WIN32)
    _set_fmode(_O_BINARY);
#endif
    const char *gg="GGWIDE.BIN", *ml="MEILI30.BIN";
    readPack("installer.bin",source,wideSize);
    readPack("newscene.bin",second,meiliSize);
    assert(status()==Card::Checking && meiliStatus()==Card::Checking);
    assert(!data() && !meiliData());
    if(argc>1){
        // Independent fresh process. Neither installer is a valid image,
        // yet boot must successfully render from the previous card files.
        source[0]^=1;
        second[0]^=1;
        scanned(true);
        assert(data() && meiliData() && data()!=source && meiliData()!=second);
        assert(matches(gg,data(),wideSize) && matches(ml,meiliData(),meiliSize));
        assert(live==2 && writes==0);
        puts("PASS cold boot with both installer arrays invalid, dual card reads, zero writes.");
        return 0;
    }
    save("song.flac","untouched",9);
    save("GGW00.TMP","foreign",7);
    save("MLI00.TMP","reserved",8);
    requestInstall();requestMeiliInstall();service(false,false);
    assert(status()==Card::Missing && meiliStatus()==Card::Missing);
    scanned(true);service(true,false);
    assert(status()==Card::Missing && meiliStatus()==Card::Missing);
    requestInstall();requestMeiliInstall();service(true,true);service(true,false);
    assert(access(gg,0)<0 && access(ml,0)<0 && !live && !writes);

    // Missing PSRAM must not trigger even a temporary write.
    noSpace=true;
    requestInstall();requestMeiliInstall();service(true,false);
    assert(status()==Card::Error && meiliStatus()==Card::Error);
    assert(!data() && !meiliData() && !live && !writes);
    noSpace=false;
    writeFails=true;
    requestMeiliInstall();requestInstall();service(true,false);
    assert(access("GGW01.TMP",0)<0 && access("MLI01.TMP",0)<0);
    assert(access(gg,0)<0 && access(ml,0)<0 && !live);
    writeFails=false;

    // A bad installer cannot publish a file. A bad *existing* file cannot
    // be overwritten, even if both commands arrive at the same time.
    second[meiliSize-1]^=1;source[wideSize-1]^=1;
    requestMeiliInstall();requestInstall();service(true,false);
    assert(status()==Card::Error && meiliStatus()==Card::Error);
    assert(access(ml,0)<0 && access(gg,0)<0 && !live);
    save(ml,second,meiliSize);save(gg,source,wideSize);
    second[meiliSize-1]^=1;source[wideSize-1]^=1;
    unsigned before=writes;
    requestMeiliInstall();requestInstall();service(true,false);
    assert(status()==Card::Error && meiliStatus()==Card::Error && !live && writes==before);
    second[meiliSize-1]^=1;source[wideSize-1]^=1;
    assert(matches(ml,second,meiliSize) && matches(gg,source,wideSize));
    second[meiliSize-1]^=1;source[wideSize-1]^=1;
    save(ml,second,meiliSize-1);save(gg,source,wideSize-1);
    requestMeiliInstall();requestInstall();service(true,false);
    assert(matches(ml,second,meiliSize-1) && matches(gg,source,wideSize-1));
    assert(writes==before && !live && !data() && !meiliData());
    assert(!unlink(ml) && !unlink(gg));

    // A request for one target must not create or re-read the other.
    scanned(true);
    requestInstall();service(true,false);
    auto* old=data();
    assert(status()==Card::Ready && old && old!=source && !memcmp(old,source,wideSize));
    assert(matches(gg,source,wideSize) && access(ml,0)<0);
    assert(!meiliData() && meiliStatus()==Card::Missing && live==1);
    before=writes;
    noSpace=true;
    requestMeiliInstall();service(true,false);
    assert(meiliStatus()==Card::Error && data()==old && live==1 && writes==before);
    noSpace=false;
    requestMeiliInstall();service(true,false);
    auto* latest=meiliData();
    assert(meiliStatus()==Card::Ready && latest && latest!=second && !memcmp(latest,second,meiliSize));
    assert(data()==old && live==2 && matches(gg,source,wideSize) && matches(ml,second,meiliSize));
    before=writes;
    requestInstall();requestMeiliInstall();service(true,false);
    assert(data()==old && meiliData()==latest && writes==before && live==2);

    scanned(false);
    assert(status()==Card::Missing && meiliStatus()==Card::Missing && !data() && !meiliData());
    assert(!memcmp(old,source,wideSize) && !memcmp(latest,second,meiliSize));
    scanned(true);
    assert(data()==old && meiliData()==latest && writes==before && live==2);
    addByte(ml);
    scanned(true);
    assert(data()==old && !meiliData() && meiliStatus()==Card::Error && !memcmp(latest,second,meiliSize));
    save(ml,second,meiliSize);addByte(gg);
    scanned(true);
    assert(!data() && status()==Card::Error && meiliData()==latest && !memcmp(old,source,wideSize));
    assert(!unlink(gg) && !unlink(ml));
    scanned(true);
    requestMeiliInstall();service(true,false);
    assert(meiliData()==latest && access(gg,0)<0 && status()==Card::Missing);
    requestInstall();service(true,false);
    assert(data()==old && meiliData()==latest && live==2);
    assert(matches("song.flac","untouched",9) && matches("GGW00.TMP","foreign",7) && matches("MLI00.TMP","reserved",8));
    assert(access("GGW01.TMP",0)<0 && access("MLI01.TMP",0)<0);
    puts("PASS independent commands, PSRAM, audio busy, short write, corrupt, truncated, extra bytes, no overwrite, SHA-256, immutable remount and unrelated files.");
}
"""

with TemporaryDirectory(prefix='snowframe-card-',ignore_cleanup_errors=True) as folder:
    work=Path(folder)
    def write(name,text):
        (work/name).write_text(text,encoding='utf8')
    code=(main/'scenecard.cpp').read_text(encoding='utf8')
    # Only the private test copy has its mount prefix and linker names replaced.
    assert code.count('/tf/')==3
    write('scenecard.cpp','\n'.join(line for line in code.replace('/tf/','').splitlines()
          if not line.startswith('extern "C" const unsigned char install')))
    write('esp_heap_caps.h',heap)
    write('esp_log.h','#define ESP_LOGI(tag,fmt,...) printf(fmt "\\n", ##__VA_ARGS__)\n#define ESP_LOGW ESP_LOGI\n')
    write('check.cpp',runner)
    write('test_sha.h','#define MBEDTLS_SHA256_C\n#define MBEDTLS_PLATFORM_C\n')
    for src,embed,dst in [('GGWIDE.BIN','GGINSTALL.BIN','installer.bin'),('MEILI30.BIN','MEILI30.BIN','newscene.bin')]:
        if args.fixture and src=='MEILI30.BIN':
            b=bytes(i%251 for i in range(9193))
            digest=','.join(str(n) for n in hashlib.sha256(b).digest())
            write('meili_meta.h','#pragma once\ninline constexpr unsigned meiliSize=9193;\ninline constexpr unsigned char meiliSHA[32]={'+digest+'};\n')
            print('Host fixture instead of production Meili pack.')
        else:
            b=(main/embed).read_bytes()
            assert (root/src).read_bytes()==b,src
        (work/dst).write_bytes(b)
    exe=work/('check.exe' if os.name=='nt' else 'check')
    subprocess.run([zig,'c++','-O2','-UNDEBUG','-DMBEDTLS_CONFIG_FILE="test_sha.h"',
                    '-I.', '-I',main, '-I',tls/'include',
                    'check.cpp',tls/'library/sha256.c',tls/'library/platform_util.c','-o',exe],
                   cwd=work,check=True)
    for cmd in ([exe],[exe,'reboot']):
        subprocess.run(cmd,cwd=work,check=True)
