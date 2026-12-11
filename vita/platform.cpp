// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform.h"
#include <vitaGL.h>
#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <psp2/kernel/threadmgr.h>
#include <vector>
#include <algorithm>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <cstdio>
#include <cmath>
#include <cstring>

namespace vita {
namespace {
unsigned diagFrame=0;
bool fullTrace=false;
struct ErrorSlot { unsigned hash=0,code=0,count=0; };
ErrorSlot errorSlots[64];
}
void log(const char* message) {
    sceIoMkdir("ux0:data/CelestiaVita",0777);
    char line[1536];
    int n=std::snprintf(line,sizeof(line),"%.*s\n",1530,message?message:"(null)");
    if(n<0)return;
    int fd=sceIoOpen("ux0:data/CelestiaVita/port.log",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
    if(fd>=0){sceIoWrite(fd,line,n);sceIoClose(fd);}
}
void beginLog(){
    sceIoMkdir("ux0:data/CelestiaVita",0777);
    sceIoRemove("ux0:data/CelestiaVita/port-prev.log");
    sceIoRename("ux0:data/CelestiaVita/port.log","ux0:data/CelestiaVita/port-prev.log");
    int fd=sceIoOpen("ux0:data/CelestiaVita/port.log",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
    if(fd>=0)sceIoClose(fd);
    SceIoStat st{};
    fullTrace=sceIoGetstat("ux0:data/CelestiaVita/trace.enable",&st)>=0;
    log(fullTrace?"DIAG detailed rendering trace enabled":"DIAG sampled render trace enabled");
}
void diagnosticFrame(unsigned frame){diagFrame=frame;}
bool traceRender(){return fullTrace||diagFrame<2||diagFrame%120==0;}
bool offlineMipsEnabled(){static const bool enabled=[](){SceIoStat st{};return sceIoGetstat("ux0:data/CelestiaVita/mips.enable",&st)>=0;}();return enabled;}
bool depthMergeEnabled(){static const bool enabled=[](){SceIoStat st{};return sceIoGetstat("ux0:data/CelestiaVita/depth-merge.enable",&st)>=0;}();return enabled;}

void glCheckpoint(const char* phase){
    for(unsigned i=0;i<4;++i){
        const unsigned code=glGetError();
        if(code==GL_NO_ERROR)break;
        unsigned hash=2166136261u;
        for(const char* c=phase;*c;++c)hash=(hash^unsigned((unsigned char)*c))*16777619u;
        ErrorSlot& slot=errorSlots[(hash^code)%64];
        if(slot.hash!=hash||slot.code!=code){slot.hash=hash;slot.code=code;slot.count=0;}
        ++slot.count;
        if(fullTrace||slot.count<=3||slot.count%120==0){
            char msg[768];
            std::snprintf(msg,sizeof(msg),"GL_ERROR frame=%u time_us=%llu phase=%s code=0x%04x count=%u",diagFrame,(unsigned long long)sceKernelGetProcessTimeWide(),phase,code,slot.count);
            log(msg);
        }
    }
}
bool preloadBudgetAvailable(){return vglMemFree(VGL_MEM_VRAM)>40u*1024u*1024u&&vglMemFree(VGL_MEM_RAM)>32u*1024u*1024u;}
void logMemory(){
    char msg[256];
    std::snprintf(msg,sizeof(msg),"MEMORY frame=%u vitaGL_RAM_free=%u vitaGL_VRAM_free=%u",diagFrame,(unsigned)vglMemFree(VGL_MEM_RAM),(unsigned)vglMemFree(VGL_MEM_VRAM));
    log(msg);
}

namespace {
GLuint loadingBackground=0, loadingText=0;
unsigned loadingLanguage=0, previousDots=3;
GLuint menuFont=0;
GLuint pauseTexture=0;
uint64_t loadingEpoch=0;
GLuint readRawTexture(const char* path,int w,int h,GLenum format){
    const size_t size=size_t(w)*h*(format==GL_RGBA?4:3);
    std::vector<unsigned char> pixels(size);
    FILE* f=std::fopen(path,"rb");
    if(!f)return 0;
    const size_t n=std::fread(pixels.data(),1,size,f);
    std::fclose(f);
    if(n!=size)return 0;
    GLuint texture=0;
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,format,w,h,0,format,GL_UNSIGNED_BYTE,pixels.data());
    return texture;
}
void quad(float x,float y,float w,float h,float u0,float v0,float u1,float v1){
    glBegin(GL_TRIANGLE_STRIP);
    glTexCoord2f(u0,v0);glVertex3f(x,y,0);
    glTexCoord2f(u1,v0);glVertex3f(x+w,y,0);
    glTexCoord2f(u0,v1);glVertex3f(x,y+h,0);
    glTexCoord2f(u1,v1);glVertex3f(x+w,y+h,0);
    glEnd();
}
}
bool loadingBegin(){
    SceAppUtilInitParam init{};
    SceAppUtilBootParam boot{};
    int lang=SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    if(sceAppUtilInit(&init,&boot)>=0){
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG,&lang);
        sceAppUtilShutdown();
    }
    switch(lang){
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR:
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT: loadingLanguage=1;break;
        case SCE_SYSTEM_PARAM_LANG_SPANISH: loadingLanguage=2;break;
        case SCE_SYSTEM_PARAM_LANG_FRENCH: loadingLanguage=3;break;
        case SCE_SYSTEM_PARAM_LANG_ITALIAN: loadingLanguage=4;break;
        case SCE_SYSTEM_PARAM_LANG_GERMAN: loadingLanguage=5;break;
        default: loadingLanguage=0;break;
    }
    loadingBackground=readRawTexture("app0:loading/background.raw",512,512,GL_RGB);
    loadingText=readRawTexture("app0:loading/text.raw",1024,512,GL_RGBA);
    if(!loadingBackground||!loadingText){log("B19: loading artwork unavailable");loadingEnd();return false;}
    loadingEpoch=sceKernelGetProcessTimeWide();
    previousDots=3;
    loadingDraw();
    log("B19: loading screen ready");
    return true;
}
void loadingDraw(){
    if(!loadingBackground||!loadingText)return;
    const unsigned dots=unsigned((sceKernelGetProcessTimeWide()-loadingEpoch)/500000u%3);
    if(dots==previousDots)return;
    previousDots=dots;
    glViewport(0,0,960,544);
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0,960,544,0,-1,1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnable(GL_TEXTURE_2D);
    glColor4f(1,1,1,1);
    glBindTexture(GL_TEXTURE_2D,loadingBackground);
    quad(0,0,960,544,0,0,1,1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D,loadingText);
    const float u=float(dots*320)/1024.0f,v=float(loadingLanguage*80)/512.0f;
    quad(320,212,320,80,u,v,u+320.0f/1024.0f,v+80.0f/512.0f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    vglSwapBuffers(GL_FALSE);
    char msg[80];std::snprintf(msg,sizeof(msg),"B19: loading frame dots=%u language=%u",dots+1,loadingLanguage);log(msg);
}
void loadingEnd(){
    if(loadingBackground||loadingText){
        glFinish();
        if(loadingBackground)glDeleteTextures(1,&loadingBackground);
        if(loadingText)glDeleteTextures(1,&loadingText);
        loadingBackground=loadingText=0;
    }
    glBindTexture(GL_TEXTURE_2D,0);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glMatrixMode(GL_PROJECTION);glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    glColor4f(1,1,1,1);
    glEnable(GL_DEPTH_TEST);
    log("B19: loading resources released");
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
    log("B19: entering vitaGL init (8 MiB legacy pool)");
    vglInitExtended(8*1024*1024,960,544,32*1024*1024,SCE_GXM_MULTISAMPLE_NONE);
    log("B19: vitaGL init returned");
    const bool ok=glGetString(GL_VERSION)!=nullptr;
    log(ok?"vitaGL context ready":"vitaGL context unavailable");
    if (!ok) return false;
    char buf[160];
    snprintf(buf,sizeof(buf),"B19: vitaGL free RAM=%u VRAM=%u",
             (unsigned)vglMemFree(VGL_MEM_RAM),(unsigned)vglMemFree(VGL_MEM_VRAM));
    log(buf);
    const GLenum infoKeys[]={GL_VENDOR,GL_RENDERER,GL_VERSION};
    const char* infoNames[]={"GL_VENDOR","GL_RENDERER","GL_VERSION"};
    for(unsigned i=0;i<3;++i){
        const GLubyte* v=glGetString(infoKeys[i]);
        char line[300];std::snprintf(line,sizeof(line),"%s=%s",infoNames[i],v?(const char*)v:"unavailable");log(line);
    }
    // The real loading artwork replaces the visible diagnostic triangle.
    loadingBegin();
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
        out.fingers=t.reportNum>=2?2:1;
        out.id=t.report[0].id;
        out.x=std::max(0.0f,std::min(959.0f,float(t.report[0].x)*0.5f));
        out.y=std::max(0.0f,std::min(543.0f,float(t.report[0].y)*0.5f));
        if(out.fingers==2){
            out.id2=t.report[1].id;
            out.x2=std::max(0.0f,std::min(959.0f,float(t.report[1].x)*0.5f));
            out.y2=std::max(0.0f,std::min(543.0f,float(t.report[1].y)*0.5f));
        }
    }
    return out;
}

unsigned systemLanguage(){return loadingLanguage;}
bool menuInit(){
    menuFont=readRawTexture("app0:loading/menu-font.raw",512,512,GL_RGBA);
    if(!menuFont)log("MENU font unavailable");
    return menuFont!=0;
}
bool freezeMenuBackground(){
    // Once per pause: capture the native framebuffer before drawing UI.
    std::vector<unsigned char> pixels(960u*544u*4u);
    glFinish();
    glReadPixels(0,0,960,544,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    if(glGetError()!=GL_NO_ERROR){log("MENU_FREEZE capture failed; live fallback");return false;}
    if(!pauseTexture)glGenTextures(1,&pauseTexture);
    glBindTexture(GL_TEXTURE_2D,pauseTexture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,960,544,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    if(glGetError()!=GL_NO_ERROR){glDeleteTextures(1,&pauseTexture);pauseTexture=0;log("MENU_FREEZE upload failed; live fallback");return false;}
    log("MENU_FREEZE captured native background");return true;
}
void drawFrozenMenuBackground(){
    glViewport(0,0,960,544);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();glOrtho(0,960,544,0,-1,1);
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    glDisable(GL_LIGHTING);glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,pauseTexture);glColor4f(1,1,1,1);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    quad(0,0,960,544,0,1,1,0);
    glDisable(GL_TEXTURE_2D);glDepthMask(GL_TRUE);glEnable(GL_DEPTH_TEST);
    glMatrixMode(GL_MODELVIEW);glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);
}
void releaseFrozenMenuBackground(){if(pauseTexture){glFinish();glDeleteTextures(1,&pauseTexture);pauseTexture=0;}}
void menuEnd(){releaseFrozenMenuBackground();if(menuFont){glFinish();glDeleteTextures(1,&menuFont);menuFont=0;}}
namespace {
void menuRect(float x,float y,float w,float h,float r,float g,float b,float a){
    glDisable(GL_TEXTURE_2D);glColor4f(r,g,b,a);
    quad(x,y,w,h,0,0,1,1);
}
void menuText(float x,float y,const std::string& str,float scale=1.0f){
    glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,menuFont);
    glColor4f(0.96f,0.97f,1.0f,1.0f);
    glBegin(GL_TRIANGLES);
    unsigned count=0;
    for(size_t i=0;i<str.size()&&count<65;++i,++count){
        unsigned ch=(unsigned char)str[i];
        if(ch>=0xc2&&ch<=0xc3&&i+1<str.size()){
            ch=((ch&31)<<6)|((unsigned char)str[++i]&63);
        }else if(ch>=128){ch='?';while(i+1<str.size()&&((unsigned char)str[i+1]&0xc0)==0x80)++i;}
        if(ch<32||ch>255)ch='?';
        float u=float(ch%16)/16.0f,v=float(ch/16)/16.0f;
        float d=1.0f/16.0f,w=32*scale;
        glTexCoord2f(u,v);glVertex3f(x,y,0);
        glTexCoord2f(u+d,v);glVertex3f(x+w,y,0);
        glTexCoord2f(u,v+d);glVertex3f(x,y+w,0);
        glTexCoord2f(u+d,v);glVertex3f(x+w,y,0);
        glTexCoord2f(u+d,v+d);glVertex3f(x+w,y+w,0);
        glTexCoord2f(u,v+d);glVertex3f(x,y+w,0);
        x+=13.3f*scale;
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}
}
void menuDraw(const std::string& title,const std::vector<std::string>& rows,unsigned selected,const std::string& footer){
    if(!menuFont)return;
    glViewport(0,0,960,544);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();glOrtho(0,960,544,0,-1,1);
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    glDisable(GL_LIGHTING);glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    menuRect(0,0,960,544,0,0,0,0.62f);
    menuRect(120,35,720,474,0.035f,0.061f,0.102f,0.95f);
    menuText(152,54,title,1.45f);
    menuRect(152,108,656,1,0.38f,0.47f,0.59f,0.7f);
    const unsigned maxRows=8;
    const unsigned first=selected>=maxRows?selected-maxRows+1:0;
    for(unsigned i=first;i<rows.size()&&i<first+maxRows;++i){
        float y=120+42.0f*(i-first);
        if(i==selected)menuRect(146,y,668,39,0.12f,0.29f,0.49f,1);
        menuText(162,y+5,rows[i],1.0f);
    }
    menuRect(152,463,656,1,0.38f,0.47f,0.59f,0.7f);
    menuText(152,477,footer,0.80f);
    glDisable(GL_BLEND);glDisable(GL_TEXTURE_2D);glDepthMask(GL_TRUE);glEnable(GL_DEPTH_TEST);
    glColor4f(1,1,1,1);
    glMatrixMode(GL_MODELVIEW);glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);
    glCheckpoint("pause_menu");
}

void swap(){ vglSwapBuffers(GL_FALSE); }
void swapDialog(){ vglSwapBuffers(GL_TRUE); }
void finish(){ sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,SCE_TOUCH_SAMPLING_STATE_STOP); sceKernelExitProcess(0); }
}
