"""Offline regression for the actual provisioning worker with fake radio and NVS."""
from pathlib import Path
import os, subprocess, tempfile

here=Path(__file__).resolve().parent
root=here.parents[1]
headers=('network.h','freertos/FreeRTOS.h','freertos/task.h','esp_event.h','esp_log.h',
         'esp_netif.h','esp_netif_sntp.h','esp_random.h','esp_timer.h','esp_wifi.h',
         'esp_wifi_default.h','nvs.h','lwip/sockets.h','fcntl.h','esp_heap_caps.h','esp_sntp.h')
with tempfile.TemporaryDirectory(prefix='sf-wifi-test-') as work:
    tmp=Path(work)
    for name in headers:
        p=tmp/name
        p.parent.mkdir(parents=True,exist_ok=True)
        p.write_text('// Provided by mock.h\n','ascii')
    if os.name=='nt':
        (tmp/'strings.h').write_text('#include <string.h>\n#define strcasecmp _stricmp\n','ascii')
    exe=tmp/('check.exe' if os.name=='nt' else 'check')
    subprocess.run([os.environ.get('ZIG','zig'),'c++','-std=c++17','-O2','-UNDEBUG','-Werror',
                    '-I',tmp,'-I',root/'board/main',here/'test.cpp','-o',exe],
                   cwd=tmp,env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(tmp/'cache')),check=True)
    result=subprocess.check_output([exe],cwd=tmp,text=True,timeout=20)
    print(result,end='')
    (here/'results.txt').write_text(result,'utf8')
