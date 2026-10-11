"""Exercise profiling wrappers with synthetic API results, without a Vita SDK.

These stand-ins test ordering/ownership/forwarding, not the platform ABI.
The real ABI and capture file are qualified separately on the devkit.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]


class HookTests(unittest.TestCase):
    def test_capture_lifecycle_display_mapping_and_failed_markers(self):
        compiler=shutil.which('g++') or shutil.which('clang++')
        if not compiler:
            self.skipTest('host C++ compiler required for synthetic hook test')
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)
            (root/'psp2/kernel').mkdir(parents=True)
            (root/'psp2/gxm.h').write_text('''#pragma once
struct SceGxmInitializeParams {};
struct SceGxmContext {};
struct SceGxmRenderTarget {};
struct SceGxmValidRegion {};
struct SceGxmSyncObject {};
struct SceGxmColorSurface {int identity;};
struct SceGxmDepthStencilSurface {};
extern "C" int sceGxmPadHeartbeat(const SceGxmColorSurface*,SceGxmSyncObject*);
''')
            (root/'psp2/sysmodule.h').write_text('''#pragma once
constexpr int SCE_SYSMODULE_RAZOR_CAPTURE=9;
constexpr int SCE_SYSMODULE_PERF=5;
extern "C" int sceSysmoduleIsLoaded(int);
extern "C" int sceSysmoduleLoadModule(int);
extern "C" int sceSysmoduleUnloadModule(int);
''')
            (root/'psp2/razor_capture.h').write_text('''#pragma once
extern "C" void sceRazorGpuCaptureSetTriggerNextFrame(const char*);
''')
            (root/'psp2/kernel/clib.h').write_text('''#pragma once
extern "C" int sceClibPrintf(const char*,...);
''')
            test=root/'test.cpp'
            test.write_text(r'''
#include <cassert>
#include <string>
#include <vector>
#include <psp2/gxm.h>
#include <xplat/profile.h>
std::vector<std::string> events;
bool loaded=false;
bool perf_loaded=false;
int perf_load_result=0;
int load_result=0,init_result=0,scene_result=0,queue_result=0,term_result=0;
int marker_result=0,pops=0;
SceGxmSyncObject* expected_sync;
int expected_color;
extern "C" int sceSysmoduleIsLoaded(int id) {return (id==5?perf_loaded:loaded)?0:-1;}
extern "C" int sceSysmoduleLoadModule(int id) {
 if(id==5){events.push_back("perf-load");perf_loaded=perf_load_result>=0;return perf_load_result;}
 events.push_back("load");loaded=load_result>=0;return load_result;
}
extern "C" int sceSysmoduleUnloadModule(int id) {
 if(id==5){events.push_back("perf-unload");perf_loaded=false;return 0;}
 events.push_back("unload");loaded=false;return 0;
}
extern "C" int __real_sceGxmInitialize(const SceGxmInitializeParams*) {events.push_back("init");return init_result;}
extern "C" int __real_sceGxmVshInitialize(const SceGxmInitializeParams*) {events.push_back("vsh");return init_result;}
extern "C" int __real_sceGxmTerminate() {events.push_back("terminate");return term_result;}
extern "C" int __real_sceGxmBeginScene(SceGxmContext*,unsigned,const SceGxmRenderTarget*,
const SceGxmValidRegion*,SceGxmSyncObject*,SceGxmSyncObject*,const SceGxmColorSurface*,
const SceGxmDepthStencilSurface*) {return scene_result;}
extern "C" int __real_sceGxmDisplayQueueAddEntry(SceGxmSyncObject*,SceGxmSyncObject* sync,const void* cb) {
 assert(sync==expected_sync && cb==nullptr);events.push_back("queue");return queue_result;
}
extern "C" int sceGxmPadHeartbeat(const SceGxmColorSurface* surface,SceGxmSyncObject* sync) {
 assert(surface->identity==expected_color && sync==expected_sync);events.push_back("heartbeat");return 0;
}
extern "C" void sceRazorGpuCaptureSetTriggerNextFrame(const char* path) {
 assert(std::string(path)=="host0:jsrf-razor-gpu.sgx");events.push_back("trigger");
}
extern "C" int sceClibPrintf(const char*,...) {return 0;}
extern "C" int sceRazorCpuPushMarkerWithHud(const char*,unsigned,unsigned) {assert(perf_loaded);return marker_result;}
extern "C" int sceRazorCpuPopMarker() {++pops;return 0;}
extern "C" int sceRazorCpuSync() {assert(perf_loaded);events.push_back("sync");return 0;}
extern "C" int __wrap_sceGxmInitialize(const SceGxmInitializeParams*);
extern "C" int __wrap_sceGxmVshInitialize(const SceGxmInitializeParams*);
extern "C" int __wrap_sceGxmTerminate();
extern "C" int __wrap_sceGxmBeginScene(SceGxmContext*,unsigned,const SceGxmRenderTarget*,
const SceGxmValidRegion*,SceGxmSyncObject*,SceGxmSyncObject*,const SceGxmColorSurface*,
const SceGxmDepthStencilSurface*);
extern "C" int __wrap_sceGxmDisplayQueueAddEntry(SceGxmSyncObject*,SceGxmSyncObject*,const void*);
int main() {
 perf_load_result=-3;
 assert(__wrap_sceGxmInitialize(nullptr)==-3 && events==std::vector<std::string>{"perf-load"});
 perf_load_result=0;events.clear();
 load_result=-4;
 assert(__wrap_sceGxmInitialize(nullptr)==-4);
 assert((events==std::vector<std::string>{"perf-load","load","perf-unload"}));
 load_result=0;init_result=-5;events.clear();
 assert(__wrap_sceGxmInitialize(nullptr)==-5);
 assert((events==std::vector<std::string>{"perf-load","load","init","unload","perf-unload"}));
 init_result=0;events.clear();
 assert(__wrap_sceGxmVshInitialize(nullptr)==0);
 assert((events==std::vector<std::string>{"perf-load","load","vsh"}));
 SceGxmSyncObject front,back,offscreen;
 SceGxmColorSurface color{10};
 assert(__wrap_sceGxmBeginScene(nullptr,0,nullptr,nullptr,nullptr,&front,&color,nullptr)==0);
 color.identity=20;
 assert(__wrap_sceGxmBeginScene(nullptr,0,nullptr,nullptr,nullptr,&back,&color,nullptr)==0);
 scene_result=-6;
 assert(__wrap_sceGxmBeginScene(nullptr,0,nullptr,nullptr,nullptr,&front,&color,nullptr)==-6);
 scene_result=0;
 // Offscreen scene has no display fragment sync and must not replace front.
 assert(__wrap_sceGxmBeginScene(nullptr,0,nullptr,nullptr,nullptr,nullptr,&color,nullptr)==0);
 expected_sync=&front;expected_color=10;queue_result=-7;events.clear();
 assert(__wrap_sceGxmDisplayQueueAddEntry(&back,&front,nullptr)==-7);
 assert((events==std::vector<std::string>{"trigger","heartbeat","sync","queue"}));
 expected_sync=&offscreen;events.clear();
 assert(__wrap_sceGxmDisplayQueueAddEntry(&front,&offscreen,nullptr)==-7);
 assert((events==std::vector<std::string>{"sync","queue"}));
 term_result=-8;events.clear();
 assert(__wrap_sceGxmTerminate()==-8 && events==std::vector<std::string>{"terminate"});
 term_result=0;events.clear();assert(__wrap_sceGxmTerminate()==0);
 assert((events==std::vector<std::string>{"terminate","unload","perf-unload"}));
 // An externally loaded capture module stays externally owned.
 loaded=perf_loaded=true;events.clear();assert(__wrap_sceGxmInitialize(nullptr)==0);
 assert(events==std::vector<std::string>{"init"});
 events.clear();assert(__wrap_sceGxmTerminate()==0);
 assert(events==std::vector<std::string>{"terminate"} && loaded && perf_loaded);
 events.clear();assert(xplat::profile_initialize()==0 && events.empty());
 marker_result=-1;{const xplat::ProfileScope failed("failed");}assert(pops==0);
 marker_result=0;{const xplat::ProfileScope good("good");}assert(pops==1);
 xplat::profile_shutdown();assert(perf_loaded && events.empty());
}
''')
            executable=root/'hooks-test'
            subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror',
                '-DJSRF_ENABLE_RAZOR=1','-DJSRF_RAZOR_GPU_FRAME=1','-I'+str(root),
                '-I'+str(ROOT/'libs/xplat/include'),str(test),
                str(ROOT/'libs/rhi/src/gles2/razor_vita.cpp'),
                str(ROOT/'libs/xplat/src/vita/profile.cpp'),'-o',str(executable)],check=True)
            subprocess.run([str(executable)],check=True)


if __name__=='__main__':
    unittest.main()
