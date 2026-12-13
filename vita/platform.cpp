#include <celengine/image.h>
#include <celengine/meshmanager.h>
#include <celengine/texmanager.h>
#include <celengine/texture.h>
#include <memory>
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
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <atomic>
#include <ctime>

namespace vita {
namespace {
unsigned diagFrame=0;
bool fullTrace=false;
struct ErrorSlot { unsigned hash=0,code=0,count=0; };
ErrorSlot errorSlots[64];
}
namespace {
// Independent session file; port.log is a compatibility mirror.
// Keep a RAM tail even if all filesystem operations fail.
constexpr size_t LogCapacity=256*1024;
bool deferMeasurementFlush=false;
constexpr unsigned TailCount=64;
std::atomic_flag logLock=ATOMIC_FLAG_INIT;
struct LogGuard {
    LogGuard(){while(logLock.test_and_set(std::memory_order_acquire))sceKernelDelayThread(100);}
    ~LogGuard(){logLock.clear(std::memory_order_release);}
};
struct LogSink {
    char path[128]={};
    uint64_t bytes=0;
    int error=0;
    bool active=false,verified=false;
};
LogSink sessionLog,compatLog;
char pendingLog[LogCapacity];
size_t pendingSize=0;
char recentLog[TailCount][192]={};
unsigned tailNext=0,tailSize=0,logFailures=0,droppedLines=0;
uint64_t lastFlush=0;
bool logStarted=false;
int rotationError=0;
void failSink(LogSink& sink,int error){
    sink.error=error<0?error:-1;
    sink.verified=false;
    ++logFailures;
}
bool createSink(LogSink& sink,const char* path,int flags){
    std::snprintf(sink.path,sizeof(sink.path),"%s",path);
    int fd=sceIoOpen(path,SCE_O_WRONLY|SCE_O_CREAT|flags,0666);
    if(fd<0){failSink(sink,fd);return false;}
    int rc=sceIoClose(fd);
    if(rc<0){failSink(sink,rc);return false;}
    sink.active=true;sink.bytes=0;sink.error=0;sink.verified=false;return true;
}
// Avoid append semantics. Confirm length and reread the newly written tail
// through a separately reopened read descriptor.
bool writeSink(LogSink& sink,const char* data,size_t size){
    if(!sink.active||!size)return false;
    int fd=sceIoOpen(sink.path,SCE_O_WRONLY,0666);
    if(fd<0){failSink(sink,fd);return false;}
    int error=0;
    SceOff seek=sceIoLseek(fd,(SceOff)sink.bytes,SCE_SEEK_SET);
    if(seek!=(SceOff)sink.bytes)error=seek<0?(int)seek:-1;
    size_t written=0;
    while(!error&&written<size){
        int n=sceIoWrite(fd,data+written,(unsigned)(size-written));
        if(n<=0){error=n<0?n:-1;break;}
        written+=(size_t)n;
    }
    int closeResult=sceIoClose(fd);
    if(!error&&closeResult<0)error=closeResult;
    if(error){failSink(sink,error);return false;}
    const uint64_t expected=sink.bytes+size;
    SceIoStat st{};
    int rc=sceIoGetstat(sink.path,&st);
    if(rc<0||(uint64_t)st.st_size!=expected){failSink(sink,rc<0?rc:-2);return false;}
    fd=sceIoOpen(sink.path,SCE_O_RDONLY,0);
    if(fd<0){failSink(sink,fd);return false;}
    char check[64];
    unsigned count=(unsigned)std::min(size,sizeof(check));
    seek=sceIoLseek(fd,(SceOff)(expected-count),SCE_SEEK_SET);
    int got=seek==(SceOff)(expected-count)?sceIoRead(fd,check,count):-1;
    closeResult=sceIoClose(fd);
    if(got!=(int)count||std::memcmp(check,data+size-count,count)!=0||closeResult<0){
        failSink(sink,got<0?got:closeResult<0?closeResult:-3);return false;
    }
    sink.bytes=expected;sink.verified=true;sink.error=0;return true;
}
void flushLocked(){
    if(!pendingSize)return;
    lastFlush=sceKernelGetProcessTimeWide();
    bool primary=writeSink(sessionLog,pendingLog,pendingSize);
    bool mirror=writeSink(compatLog,pendingLog,pendingSize);
    if(primary||mirror){
        // Never present an incomplete sink as a complete session.
        if(!primary)sessionLog.active=false;
        if(!mirror)compatLog.active=false;
        pendingSize=0;
    }
}
void appendLocked(const char* message){
    char line[1536];int n=std::snprintf(line,sizeof(line),"%.*s\n",1530,message?message:"(null)");
    if(n<=0)return;
    std::snprintf(recentLog[tailNext],sizeof(recentLog[tailNext]),"%.190s",message?message:"(null)");
    tailNext=(tailNext+1)%TailCount;if(tailSize<TailCount)++tailSize;
    if(pendingSize+(size_t)n>sizeof(pendingLog)&&!deferMeasurementFlush)flushLocked();
    if(pendingSize+(size_t)n>sizeof(pendingLog)){++droppedLines;return;}
    std::memcpy(pendingLog+pendingSize,line,(size_t)n);pendingSize+=(size_t)n;
}
bool urgent(const char* msg){
    return msg&&(std::strstr(msg,"startup ===")||std::strstr(msg,"first frame OK")||
        std::strstr(msg,"LAB FAIL")||std::strstr(msg,"FATAL:")||
        std::strstr(msg,"CPU LAB PASS all journeys")||std::strstr(msg,"BENCH complete")||
        std::strstr(msg,"LAB DSO READY")||std::strstr(msg,"LAB PASS all"));
}
}
void log(const char* message){
    LogGuard guard;
    appendLocked(message);
    if(!deferMeasurementFlush&&(urgent(message)||sceKernelGetProcessTimeWide()-lastFlush>=1000000u))flushLocked();
}
void flushLog(){
    LogGuard guard;flushLocked();
}
void beginLog(){
    LogGuard guard;
    if(logStarted)return;
    logStarted=true;
    sceIoMkdir("ux0:data",0777);
    sceIoMkdir("ux0:data/CelestiaVita",0777);
    const unsigned stamp=(unsigned)std::time(nullptr);
    const unsigned nonce=(unsigned)sceKernelGetProcessTimeWide();
    // EXCL prevents overwriting another launch even if RTC is invalid.
    for(unsigned location=0;location<2&&!sessionLog.active;++location){
        for(unsigned attempt=0;attempt<8&&!sessionLog.active;++attempt){
            char name[64];std::snprintf(name,sizeof(name),"B29-%08x-%08x-%u.log",stamp,nonce,attempt);
            char path[128];std::snprintf(path,sizeof(path),"%s/%s",location?"ux0:data":"ux0:data/CelestiaVita",name);
            createSink(sessionLog,path,SCE_O_EXCL);
        }
    }
    SceIoStat st{};
    const char* compat="ux0:data/CelestiaVita/port.log";
    if(sceIoGetstat(compat,&st)>=0){
        sceIoRemove("ux0:data/CelestiaVita/port-prev.log");
        rotationError=sceIoRename(compat,"ux0:data/CelestiaVita/port-prev.log");
        if(rotationError<0)++logFailures;
    }
    createSink(compatLog,compat,SCE_O_TRUNC);
    const bool performance=sceIoGetstat("ux0:data/CelestiaVita/benchmark.enable",&st)>=0||
        sceIoGetstat("ux0:data/CelestiaVita/hubble-bench.enable",&st)>=0;
    fullTrace=!performance&&sceIoGetstat("ux0:data/CelestiaVita/trace.enable",&st)>=0;
    char msg[256];std::snprintf(msg,sizeof(msg),"LOG_SESSION build=B29 file=%s rtc=%u nonce=%u",sessionLog.path,stamp,nonce);
    appendLocked(msg);
    appendLocked("LOG_REVISION " VITA_BUILD_REVISION);
    appendLocked(fullTrace?"DIAG detailed rendering trace enabled":"DIAG sampled render trace enabled");
    flushLocked();
}
std::vector<std::string> diagnosticLogRows(){
    LogGuard guard;flushLocked();
    std::vector<std::string> result;
    const LogSink& best=sessionLog.verified?sessionLog:compatLog.verified?compatLog:sessionLog;
    char msg[160];
    result.push_back(best.verified?"B29: gravacao confirmada":"B29: ERRO NA GRAVACAO");
    std::string path=best.path;
    size_t slash=path.find_last_of('/');
    result.push_back(path.empty()?"Nenhum arquivo criado":path.substr(0,slash+1));
    if(!path.empty())result.push_back(path.substr(slash+1));
    std::snprintf(msg,sizeof(msg),"Bytes confirmados: %llu",(unsigned long long)best.bytes);result.push_back(msg);
    result.push_back(std::string("Commit: ")+std::string(VITA_BUILD_REVISION).substr(0,12));
    std::snprintf(msg,sizeof(msg),"Sessao: %s / port.log: %s",sessionLog.verified?"OK":"ERRO",compatLog.verified?"OK":"ERRO");result.push_back(msg);
    std::snprintf(msg,sizeof(msg),"Erros: %u / descartados: %u",logFailures,droppedLines);result.push_back(msg);
    std::snprintf(msg,sizeof(msg),"IO: %08x / %08x / rot: %08x",(unsigned)sessionLog.error,(unsigned)compatLog.error,(unsigned)rotationError);result.push_back(msg);
    result.push_back("--- Ultimas linhas em RAM ---");
    for(unsigned i=0;i<tailSize;++i)result.push_back(std::string(recentLog[(tailNext+TailCount-tailSize+i)%TailCount]).substr(0,48));
    return result;
}
void diagnosticFrame(unsigned frame){
    diagFrame=frame;
    LogGuard guard;
    if(!deferMeasurementFlush&&pendingSize&&sceKernelGetProcessTimeWide()-lastFlush>=1000000u)flushLocked();
}
bool traceRender(){return !deferMeasurementFlush&&(fullTrace||diagFrame<2||diagFrame%120==0);}
int hubbleModelMode(){
    static const int mode=[](){
        SceIoStat st{};
        if(sceIoGetstat("ux0:data/CelestiaVita/hubble-bench.enable",&st)<0)return 0;
        if(sceIoGetstat("ux0:data/CelestiaVita/hubble-ceiling.enable",&st)>=0)return 2;
        if(sceIoGetstat("ux0:data/CelestiaVita/hubble-original.enable",&st)>=0)return 1;
        return 0;
    }();
    return mode;
}
bool opaqueBufferTrial(){static const bool enabled=[](){FILE* f=std::fopen("ux0:data/CelestiaVita/opaque-vbo.enable","rb");if(!f)return false;std::fclose(f);return true;}();return enabled;}
bool hubbleBufferTrial(){
    static const bool enabled=[](){
        SceIoStat st{};
        return sceIoGetstat("ux0:data/CelestiaVita/hubble-bench.enable",&st)>=0&&
               sceIoGetstat("ux0:data/CelestiaVita/hubble-vbo.enable",&st)>=0;
    }();
    return enabled;
}
bool uploadModelBuffer(unsigned target,unsigned& id,const void* data,unsigned bytes){
    if(!bytes||!data||bytes>4u*1024u*1024u)return false;
    glCheckpoint("before_static_model_buffer");
    GLuint buffer=0;glGenBuffers(1,&buffer);
    if(!buffer){log("MODEL_BUFFER fallback allocation");return false;}
    glBindBuffer(target,buffer);
    glBufferData(target,bytes,data,GL_STATIC_DRAW);
    GLint size=0;glGetBufferParameteriv(target,GL_BUFFER_SIZE,&size);
    const unsigned error=glGetError();
    glBindBuffer(target,0);
    if(error!=GL_NO_ERROR||size!=(GLint)bytes){
        glDeleteBuffers(1,&buffer);
        char msg[128];std::snprintf(msg,sizeof(msg),"MODEL_BUFFER fallback target=%u bytes=%u size=%d error=%x",target,bytes,size,error);log(msg);
        return false;
    }
    id=buffer;
    char msg[96];std::snprintf(msg,sizeof(msg),"MODEL_BUFFER static target=%u bytes=%u",target,bytes);log(msg);return true;
}
void bindModelBuffer(unsigned target,unsigned id){glBindBuffer(target,id);}
void deleteModelBuffer(unsigned id){GLuint buffer=id;if(buffer)glDeleteBuffers(1,&buffer);}
void setLogMeasurement(bool active){
    LogGuard guard;
    if(active&&!deferMeasurementFlush)flushLocked();
    deferMeasurementFlush=active;
    if(!active)flushLocked();
}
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
GLuint menuFont=0,menuIcons=0,onlinePhoto=0;float photoW=0,photoH=0;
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
    if(!loadingBackground||!loadingText){log("B29: loading artwork unavailable");loadingEnd();return false;}
    loadingEpoch=sceKernelGetProcessTimeWide();
    previousDots=3;
    loadingDraw();
    log("B29: loading screen ready");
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
    char msg[80];std::snprintf(msg,sizeof(msg),"B29: loading frame dots=%u language=%u",dots+1,loadingLanguage);log(msg);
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
    log("B29: loading resources released");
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
    log("B29: entering vitaGL init (8 MiB legacy pool)");
    vglInitExtended(8*1024*1024,960,544,32*1024*1024,SCE_GXM_MULTISAMPLE_NONE);
    log("B29: vitaGL init returned");
    const bool ok=glGetString(GL_VERSION)!=nullptr;
    log(ok?"vitaGL context ready":"vitaGL context unavailable");
    if (!ok) return false;
    char buf[160];
    snprintf(buf,sizeof(buf),"B29: vitaGL free RAM=%u VRAM=%u",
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
    menuIcons=readRawTexture("app0:loading/menu-icons.raw",512,256,GL_RGBA);
    if(!menuFont||!menuIcons)log("MENU assets unavailable");
    else log("MENU Lucide atlas loaded");
    return menuFont!=0&&menuIcons!=0;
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
void menuEnd(){menuPhoto("");releaseFrozenMenuBackground();if(menuFont){glFinish();glDeleteTextures(1,&menuFont);menuFont=0;}if(menuIcons){glDeleteTextures(1,&menuIcons);menuIcons=0;}}
namespace {
void menuRect(float x,float y,float w,float h,float r,float g,float b,float a){
    glDisable(GL_TEXTURE_2D);glColor4f(r,g,b,a);
    quad(x,y,w,h,0,0,1,1);
}
void menuText(float x,float y,const std::string& str,float scale=1.0f,unsigned limit=65,float alpha=1.0f){
    glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,menuFont);
    glColor4f(0.96f,0.97f,1.0f,alpha);
    glBegin(GL_TRIANGLES);
    unsigned count=0;
    for(size_t i=0;i<str.size()&&count<limit;++i,++count){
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
void rounded(float x,float y,float w,float h,float radius,float r,float g,float b,float a){
    glDisable(GL_TEXTURE_2D);glColor4f(r,g,b,a);
    glBegin(GL_TRIANGLES);
    const float cx[]={x+w-radius,x+w-radius,x+radius,x+radius},cy[]={y+radius,y+h-radius,y+h-radius,y+radius};
    float px=x+w-radius,py=y;
    for(int corner=0;corner<4;++corner)for(int j=0;j<=8;++j){float angle=(-90.0f+90.0f*corner+90.0f*j/8)*0.01745329252f;float nx=cx[corner]+radius*std::cos(angle),ny=cy[corner]+radius*std::sin(angle);glVertex3f(x+w/2,y+h/2,0);glVertex3f(px,py,0);glVertex3f(nx,ny,0);px=nx;py=ny;}
    glVertex3f(x+w/2,y+h/2,0);glVertex3f(px,py,0);glVertex3f(x+w-radius,y,0);glEnd();
}
void iconDraw(unsigned i,float x,float y,float size=36,float alpha=1){
    if(i>=32||!menuIcons)return;
    glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,menuIcons);glColor4f(1,1,1,alpha);
    const float u=(i%8*64+8)/512.0f,v=(i/8*64+8)/256.0f;
    quad(x-size/2,y-size/2,size,size,u,v,u+48.0f/512.0f,v+48.0f/256.0f);
    glDisable(GL_TEXTURE_2D);
}
void toolbarIcon(unsigned i,float x,float y,bool object){
    static const unsigned ids[]={0,2,3,4,5};
    iconDraw(i==0&&!object?1:ids[i],x,y,38);
}

}
void menuPhoto(const std::string& filename){
    if(onlinePhoto){glFinish();glDeleteTextures(1,&onlinePhoto);onlinePhoto=0;}
    if(filename.empty())return;
    std::unique_ptr<Image> im(LoadImageFromFile(filename));if(!im||im->getWidth()<1||im->getHeight()<1||im->getWidth()>512||im->getHeight()>512||im->isCompressed())return;
    const int w=im->getWidth(),h=im->getHeight(),components=im->getComponents();if(components!=3&&components!=4)return;
    std::vector<unsigned char> pixels(512*512*4,0);for(int y=0;y<h;++y){auto* src=im->getPixelRow(y);for(int x=0;x<w;++x){auto* dst=&pixels[(y*512+x)*4];dst[0]=src[x*components];dst[1]=src[x*components+1];dst[2]=src[x*components+2];dst[3]=components==4?src[x*components+3]:255;}}
    glGenTextures(1,&onlinePhoto);glBindTexture(GL_TEXTURE_2D,onlinePhoto);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,512,512,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());photoW=w;photoH=h;
}
void menuDraw(const std::string& title,const std::vector<std::string>& rows,unsigned selected,const std::string& footer,unsigned first,unsigned style,bool objectMode,const std::string& detail){
    if(!menuFont)return;
    glViewport(0,0,960,544);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();glOrtho(0,960,544,0,-1,1);
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    glDisable(GL_LIGHTING);glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    if(style==7){
        menuRect(12,10,640,86,.025f,.035f,.05f,.82f);
        for(unsigned i=0;i<rows.size()&&i<3;++i)menuText(22,12+25*i,rows[i],.70f,75);
        menuRect(12,501,936,32,.025f,.035f,.05f,.78f);
        menuText(20,502,footer,.67f,90);
        menuRect(468,271,24,2,.8f,.94f,1,.85f);menuRect(479,260,2,24,.8f,.94f,1,.85f);
    }else if(style==1){
        rounded(886,107,62,330,31,0.09f,0.10f,0.12f,0.94f);
        for(unsigned i=0;i<5;++i){float y=140+66*i;if(i==selected)rounded(894,y-25,46,50,23,0.22f,0.23f,0.26f,0.9f);toolbarIcon(i,917,y,objectMode);}
        if(!detail.empty()){const float ww=std::min(680.0f,40.0f+detail.size()*10.0f);rounded((960-ww)/2,450,ww,44,13,0.08f,0.09f,0.11f,0.94f);menuText((960-ww)/2+20,457,detail,0.78f,70);}
    }else if(style==4){
        menuRect(0,0,960,544,0,0,0,0.45f);
        rounded(100,126,760,292,26,0.105f,0.105f,0.115f,1);
        iconDraw(31,480,168,46);
        const float scale=std::min(1.0f,680.0f/(13.3f*std::max<size_t>(1,title.size())));
        menuText(140,215,title,scale,90);
        for(unsigned i=0;i<2&&i<rows.size();++i){float x=145+350*i;rounded(x,298,320,54,25,i==selected?0.35f:0.17f,i==selected?0.50f:0.18f,i==selected?0.96f:0.20f,1);menuText(x+22,307,rows[i],1.0f,20);}
    }else if(style==3){
        menuRect(0,0,960,544,0,0,0,0.35f);
        rounded(120,22,720,506,25,0.105f,0.105f,0.115f,0.99f);
        rounded(438,30,84,4,2,0.40f,0.40f,0.42f,1);
        menuText(480-std::min<size_t>(title.size(),42)*7.0f,48,title,1.05f,42);
        menuRect(142,88,676,1,0.23f,0.23f,0.24f,1);
        menuText(144,96,detail,0.74f,88,0.84f);
        for(unsigned i=0;i<rows.size()&&i<13;++i){float x=144+336*(i%2),y=153+49*(i/2);
            rounded(x+6,y+3,324,40,20,i==selected?0.35f:0.27f,i==selected?0.50f:0.40f,0.96f,1.0f);
            menuText(x+16,y+7,rows[i],0.82f,35,1.0f);}
    }else if(style==2){
        menuRect(0,0,960,544,0,0,0,0.45f);
        menuRect(550,0,410,544,0.045f,0.045f,0.05f,0.99f);
        iconDraw(4,580,65,30);menuText(608,48,title,0.93f,25);
        menuRect(570,108,365,1,0.24f,0.24f,0.24f,1);
        first=std::min(first,rows.size()>8?unsigned(rows.size()-8):0u);
        for(unsigned i=first;i<rows.size()&&i<first+8;++i){float y=120+42.0f*(i-first);
            if(i==selected)rounded(558,y,376,40,8,0.18f,0.18f,0.20f,1);
            const bool disabled=rows[i].find("(unavailable)")!=std::string::npos||rows[i].find("(indispon")!=std::string::npos;
            static const unsigned sidebarIds[]={6,7,3,8,9,1,10,11,12,13,14,15,16,17,18,19,20,21,13,9};iconDraw(sidebarIds[i<sizeof(sidebarIds)/sizeof(sidebarIds[0])?i:0],580,y+20,27,disabled?0.45f:1);
            menuText(608,y+5,rows[i],0.76f,31,disabled?0.43f:1);
            if(i==0||i==4||i==8||i==11||i==14)menuRect(608,y+40,325,1,0.22f,0.22f,0.23f,1);
        }
        if(rows.size()>8){float hh=336.0f*8/rows.size();rounded(943,120+(336-hh)*first/(rows.size()-8),5,hh,2.5f,0.55f,0.55f,0.56f,1);}
        menuText(570,482,"START / O: Back",0.73f,32,0.64f);
    }else{
    menuRect(0,0,960,544,0.0f,0.0f,0.0f,0.40f);
    rounded(76,28,808,488,24,0.105f,0.105f,0.115f,0.99f);
    rounded(438,37,84,4,2,0.40f,0.40f,0.42f,1);
    menuText(100,65,title,1.20f,44);
    menuRect(100,110,760,1,0.30f,0.43f,0.54f,0.55f);
    const unsigned maxRows=8;
    first=std::min(first,rows.size()>maxRows?unsigned(rows.size()-maxRows):0u);
    for(unsigned i=first;i<rows.size()&&i<first+maxRows;++i){
        const float y=120+42.0f*(i-first);
        if(i==selected){
            rounded(92,y,744,39,18,0.27f,0.40f,0.96f,1);
        }else menuRect(100,y+40,724,1,0.22f,0.31f,0.41f,0.35f);
        const auto split=rows[i].find(" | ");
        if(split!=std::string::npos){
            const auto label=rows[i].substr(0,split);
            const auto detail=rows[i].substr(split+3);
            menuText(112,y-1,label,0.94f,54);
            std::string secondary=detail;
            if(detail.size()&&detail[0]=='#')secondary="Catalog ID "+detail.substr(1);
            else {const auto last=detail.rfind('/');if(last!=std::string::npos)secondary=detail.substr(0,last);}
            menuText(114,y+21,secondary,0.56f,90,0.66f);
        }else menuText(112,y+4,rows[i],style==6&&onlinePhoto?0.72f:0.93f,style==6&&onlinePhoto?49:56);
        if(i==selected)menuText(811,y+6,">",0.75f,1);
    }
    if(rows.size()>maxRows){
        const float height=std::max(18.0f,336.0f*maxRows/rows.size());
        const float top=120+(336-height)*first/(rows.size()-maxRows);
        menuRect(851,120,5,336,0.18f,0.25f,0.34f,1);
        menuRect(848,top,11,height,0.42f,0.70f,0.86f,1);
    }
    if(style==6&&onlinePhoto){rounded(625,128,214,312,12,0.13f,0.13f,0.15f,1);const float scale=std::min(194.0f/photoW,290.0f/photoH);float ww=photoW*scale,hh=photoH*scale;glEnable(GL_TEXTURE_2D);glBindTexture(GL_TEXTURE_2D,onlinePhoto);glColor4f(1,1,1,1);quad(732-ww/2,284-hh/2,ww,hh,0,0,photoW/512,photoH/512);glDisable(GL_TEXTURE_2D);}
    if(style==5){float progress=std::max(0.0f,std::min(100.0f,float(std::atof(detail.c_str()))));rounded(120,306,720,24,12,0.20f,0.20f,0.23f,1);if(progress>1)rounded(120,306,720*progress/100,24,std::min(12.0f,360*progress/100),0.27f,0.40f,0.96f,1);menuText(440,340,detail,0.85f,12);}
    menuRect(100,463,760,1,0.30f,0.43f,0.54f,0.55f);
    char count[64];std::snprintf(count,sizeof(count),"%u / %u",rows.empty()?0:selected+1,(unsigned)rows.size());
    menuText(100,478,footer,0.70f,67,0.85f);
    menuText(760,478,count,0.68f,12,0.73f);
    }
    glDisable(GL_BLEND);glDisable(GL_TEXTURE_2D);glDepthMask(GL_TRUE);glEnable(GL_DEPTH_TEST);
    glColor4f(1,1,1,1);
    glMatrixMode(GL_MODELVIEW);glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);
    glCheckpoint("pause_menu");
}


namespace {
struct RocketBatch {
    std::vector<float> xyz,uv;
    ResourceHandle tex=-1;
    float r=.72f,g=.76f,b=.8f;
};
std::vector<RocketBatch> rocketBatches;
}
bool rocketModelReady(){return !rocketBatches.empty();}
void clearRocketModel(){std::vector<RocketBatch>().swap(rocketBatches);}
bool loadRocketModel(const std::string& root,const std::string& file){
    clearRocketModel();
    // Use original 1.6.4 loaders and the selected add-on's own texture search path.
    // Direct ownership avoids keeping every flown model resident in the global manager.
    try {
        GeometryInfo info(file,root);
        std::unique_ptr<Geometry> geometry(info.load(info.resolve("models")));
        Model* model=dynamic_cast<Model*>(geometry.get());if(!model)return false;
        unsigned total=0;
        for(unsigned m=0;auto* mesh=model->getMesh(m);++m){
            const auto& vd=mesh->getVertexDescription();const auto& pos=vd.getAttribute(Mesh::Position);
            const auto& uv=vd.getAttribute(Mesh::Texture0);
            if(pos.format!=Mesh::Float3||vd.stride<pos.offset+12)continue;
            const bool textured=uv.format==Mesh::Float2&&vd.stride>=uv.offset+8;
            auto* raw=static_cast<const unsigned char*>(mesh->getVertexData());if(!raw)continue;
            for(unsigned g=0;g<mesh->getGroupCount();++g){
                auto* group=mesh->getGroup(g);if(!group||!group->indices)continue;
                if(group->prim!=Mesh::TriList&&group->prim!=Mesh::TriStrip&&group->prim!=Mesh::TriFan)continue;
                RocketBatch batch;
                if(group->materialIndex<model->getMaterialCount()){
                    auto* mat=model->getMaterial(group->materialIndex);
                    if(mat&&textured)batch.tex=mat->maps[Mesh::DiffuseMap];
                }
                unsigned triangles=group->prim==Mesh::TriList?group->nIndices/3:(group->nIndices>=3?group->nIndices-2:0);
                for(unsigned t=0;t<triangles;++t){
                    if(total>=120000){clearRocketModel();log("ROCKET model exceeds 120k triangle budget");return false;}
                    unsigned ia,ib,ic;
                    if(group->prim==Mesh::TriList){ia=t*3;ib=ia+1;ic=ia+2;}
                    else if(group->prim==Mesh::TriFan){ia=0;ib=t+1;ic=t+2;}
                    else{ia=t;ib=t+1;ic=t+2;if(t&1)std::swap(ia,ib);}
                    unsigned idx[]={group->indices[ia],group->indices[ib],group->indices[ic]};
                    if(idx[0]>=mesh->getVertexCount()||idx[1]>=mesh->getVertexCount()||idx[2]>=mesh->getVertexCount())continue;
                    float p[3][3],q[3][2]={};bool finite=true;
                    for(unsigned k=0;k<3;++k){
                        const auto* vertex=raw+size_t(idx[k])*vd.stride;std::memcpy(p[k],vertex+pos.offset,12);
                        if(textured)std::memcpy(q[k],vertex+uv.offset,8);
                        for(float x:p[k])if(!std::isfinite(x))finite=false;
                        for(float x:q[k])if(!std::isfinite(x))finite=false;
                    }
                    if(!finite)continue;
                    for(unsigned k=0;k<3;++k){batch.xyz.insert(batch.xyz.end(),p[k],p[k]+3);batch.uv.insert(batch.uv.end(),q[k],q[k]+2);}
                    ++total;
                    if(batch.xyz.size()>=9*1024){RocketBatch next;next.tex=batch.tex;rocketBatches.push_back(std::move(batch));batch=std::move(next);}
                }
                if(!batch.xyz.empty())rocketBatches.push_back(std::move(batch));
            }
        }
        if(rocketBatches.empty())return false;
        log(("ROCKET model loaded "+file+" triangles="+std::to_string(total)).c_str());return true;
    }catch(...){clearRocketModel();log("ROCKET model load failed");return false;}
}
void drawRocketModel(){
    if(!rocketModelReady())return;
    // Camera-space chase model, independent of the add-on's historical orbit.
    // Render on the graphics owner, with bounded client batches as for Voyager.
    const GLenum caps[]={GL_LIGHTING,GL_BLEND,GL_DEPTH_TEST,GL_CULL_FACE,GL_TEXTURE_2D};
    GLboolean old[5];for(unsigned i=0;i<5;++i)old[i]=glIsEnabled(caps[i]);
    glDisable(GL_LIGHTING);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();
    const GLfloat projection[16]={1.133337f,0,0,0,0,2,0,0,0,0,-1.013423f,-1,0,0,-.4026846f,0};glLoadMatrixf(projection);
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    glTranslatef(0,-.7f,-4.3f);glRotatef(20,1,0,0);glRotatef(180,0,1,0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER,0);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
    glDisableClientState(GL_COLOR_ARRAY);glDisableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_VERTEX_ARRAY);
    for(const auto& b:rocketBatches){
        Texture* tex=b.tex>=0?GetTextureManager()->find(b.tex):nullptr;
        if(tex){glEnable(GL_TEXTURE_2D);tex->bind();glEnableClientState(GL_TEXTURE_COORD_ARRAY);glTexCoordPointer(2,GL_FLOAT,0,b.uv.data());glColor4f(1,1,1,1);}
        else{glDisable(GL_TEXTURE_2D);glDisableClientState(GL_TEXTURE_COORD_ARRAY);glColor4f(b.r,b.g,b.b,1);}
        glVertexPointer(3,GL_FLOAT,0,b.xyz.data());glDrawArrays(GL_TRIANGLES,0,b.xyz.size()/3);
    }
    glDisableClientState(GL_VERTEX_ARRAY);glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);
    for(unsigned i=0;i<5;++i){if(old[i])glEnable(caps[i]);else glDisable(caps[i]);}
    glColor4f(1,1,1,1);glCheckpoint("rocket_model");
}

void swap(){ vglSwapBuffers(GL_FALSE); }
void swapDialog(){ vglSwapBuffers(GL_TRUE); }
void finish(){ flushLog(); sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT,SCE_TOUCH_SAMPLING_STATE_STOP); sceKernelExitProcess(0); }
}
