// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform.h"
#include <vitaGL.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <cstdio>
#include <cmath>
#include <cstring>

namespace vita {
void log(const char* text) {
    sceIoMkdir("ux0:data/CelestiaVita", 0777);
    int fd=sceIoOpen("ux0:data/CelestiaVita/port.log", SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND, 0666);
    if(fd>=0){ sceIoWrite(fd,text,strlen(text)); sceIoWrite(fd,"\n",1); sceIoClose(fd); }
}
bool start(){
    // vitaGL needs the separately installed PSM runtime shader compiler.
    // Avoid entering the runtime compiler with a missing module.
    SceIoStat stat{};
    if(sceIoGetstat("ur0:data/libshacccg.suprx",&stat)<0 &&
       sceIoGetstat("ur0:data/external/libshacccg.suprx",&stat)<0){
        log("FATAL: missing PSM runtime shader compiler (libshacccg.suprx)");
        return false;
    }
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,SCE_TOUCH_SAMPLING_STATE_START);
    log("B02: entering vitaGL init (8 MiB legacy pool)");
    vglInitExtended(8*1024*1024,960,544,32*1024*1024,SCE_GXM_MULTISAMPLE_NONE);
    log("B02: vitaGL init returned");
    const bool ok=glGetString(GL_VERSION)!=nullptr;
    log(ok?"vitaGL context ready":"vitaGL context unavailable");
    if (!ok) return false;
    char buf[160];
    snprintf(buf,sizeof(buf),"B02: vitaGL free RAM=%u VRAM=%u",
             (unsigned)vglMemFree(VGL_MEM_RAM),(unsigned)vglMemFree(VGL_MEM_VRAM));
    log(buf);
    // Validate the immediate pipeline before handing over to the desktop core.
    glViewport(0,0,960,544);
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    log("B02: clear complete, testing immediate geometry");
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glColor4f(0.15f,0.22f,0.35f,1.0f);
    glBegin(GL_TRIANGLES);
    glVertex3f(-0.02f,-0.02f,0); glVertex3f(0.02f,-0.02f,0); glVertex3f(0,0.02f,0);
    glEnd();
    log("B02: immediate geometry complete");
    vglSwapBuffers(GL_FALSE);
    log("B02: first swap complete");
    return true;
}
static float axis(unsigned char n){
    const float x=(float(n)-127.5f)/127.5f;
    const float a=std::fabs(x);
    return a<0.15f?0.0f:std::copysign((a-0.15f)/0.85f,x);
}
Input poll(){
    SceCtrlData p{}; SceTouchData t{}; Input out{};
    if(sceCtrlPeekBufferPositive(0,&p,1)>0){
        const uint32_t masks[]={SCE_CTRL_UP,SCE_CTRL_DOWN,SCE_CTRL_LEFT,SCE_CTRL_RIGHT,SCE_CTRL_CROSS,SCE_CTRL_CIRCLE,SCE_CTRL_SQUARE,SCE_CTRL_TRIANGLE,SCE_CTRL_LTRIGGER,SCE_CTRL_RTRIGGER,SCE_CTRL_START,SCE_CTRL_SELECT};
        for(unsigned i=0;i<12;i++) if(p.buttons&masks[i]) out.buttons|=1u<<i;
        out.lx=axis(p.lx);out.ly=axis(p.ly);out.rx=axis(p.rx);out.ry=axis(p.ry);
    }
    if(sceTouchPeek(SCE_TOUCH_PORT_FRONT,&t,1)>0&&t.reportNum){
        out.touching=true;
        out.x=float(t.report[0].x)*960.0f/1920.0f;
        out.y=float(t.report[0].y)*544.0f/1088.0f;
        if(out.x>959)out.x=959;if(out.y>543)out.y=543;
    }
    return out;
}
void swap(){ vglSwapBuffers(GL_FALSE); }
void finish(){ sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,SCE_TOUCH_SAMPLING_STATE_STOP); sceKernelExitProcess(0); }
}
