// SPDX-License-Identifier: GPL-2.0-or-later
// Frontend for the original Celestia 1.6.4 core.
#include "platform.h"
#include "navigation_ui.h"
#include "addon_manager.h"
#include "clock_sync.h"
#include "localization.h"
#include "neon_lab.h"
#include <celestia/celestiacore.h>
#include <celengine/astro.h>
#include <celengine/simulation.h>
#include <celengine/observer.h>
#include <celengine/selection.h>
#include <celengine/universe.h>
#include <celengine/stardb.h>
#include <celengine/dsodb.h>
#include <celengine/render.h>
#include <celengine/texmanager.h>
#include <celengine/body.h>
#include <celengine/surface.h>
#include <celengine/atmosphere.h>
#include <celutil/reshandle.h>
#include <celengine/meshmanager.h>
#include <GL/gl.h>
#include <cstdio>
#include <cstring>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <atomic>
#include <algorithm>
#include <vector>
#include <cmath>
#include <ctime>
#include <cstdlib>
#include <unistd.h>
#include <memory>
#include <string>
#include <new>
#include <exception>

// Reserve a dedicated CPU heap for the star/deep-sky catalog and Lua.
extern "C" { unsigned int _newlib_heap_size_user = 160u * 1024u * 1024u; }

const char* vitaTranslate(const char* key){return vita::localText(key,vita::localeLanguage());}
namespace vita {
static unsigned dsoSprites=0;
void dsoLabRecord(unsigned n){dsoSprites+=n;}
void reportRenderStages(unsigned frame);
void reportModels(unsigned frame);
void setPresentationVsync(bool enabled);
void initHardwareBudget();
}
namespace {
// The same engine and renderer are exercised by the internal test mode.
struct PlanetCase { const char* path; double radius; };
const PlanetCase planets[] = {
    {"Sol/Mercury",2439.4},{"Sol/Venus",6051.8},{"Sol/Earth",6378.1366},
    {"Sol/Mars",3396.19},{"Sol/Jupiter",71488},{"Sol/Saturn",60268},
    {"Sol/Uranus",25556.6},{"Sol/Neptune",24760.6},{"Sol/Pluto",1188.3},
    {"Sol/Earth/ISS",0},{"Sol/Earth/Hubble",0},{"Sol/Neptune/Larissa",0}
};
constexpr unsigned planetCount=sizeof(planets)/sizeof(planets[0]);
struct DSOCase {const char* name;const char* kind;bool sprites;};
const DSOCase deepCases[]={{"Via lactea","galaxy",true},{"M31","galaxy",true},{"M13","globular",true},{"M44","opencluster",false},{"M45","opencluster",false}};
constexpr unsigned deepCount=sizeof(deepCases)/sizeof(deepCases[0]);

bool markerExists(const char* path){
    FILE* f=std::fopen(path,"rb");
    if(!f)return false;
    std::fclose(f);return true;
}
// Inspection exposure is an explicit display-only fallback for the Voyager
// twins, whose native fixed-function lighting is unverified at this scale.
// Never alter their ephemerides, size, geometry, or other objects' lighting.
void configureVoyagerExposure(Simulation& sim){
    const bool physical=markerExists("ux0:data/CelestiaVita/voyager-physical-light.enable");
    for(const char* path:{"Sol/Voyager 1","Sol/Voyager 2"}){
        auto s=sim.findObjectFromPath(path);
        if(!s.body())continue;
        auto& surface=s.body()->getSurface();
        if(!physical)surface.appearanceFlags|=Surface::Emissive;
        char msg[200];std::snprintf(msg,sizeof(msg),"VOYAGER_EXPOSURE path=%s mode=%s",path,physical?"physical":"inspection_unlit");
        vita::log(msg);
    }
}
// Host-side screenshots validate actual presented pixels. Never infer
// visibility from Vita3K's uncalibrated glReadPixels implementation.
bool voyagerVisualTest(CelestiaCore& core,vita::NavigationUI& ui){
    auto& sim=*core.getSimulation();
    const double savedTime=sim.getTime();
    auto* renderer=core.getRenderer();
    const auto labels=renderer->getLabelMode();
    const auto flags=renderer->getRenderFlags();
    renderer->setLabelMode(0);
    renderer->setRenderFlags(flags&~Renderer::ShowMarkers);
    auto hold=[&](const std::string& phase,float red,float green){
        const bool calibrate=red>=0;
        const std::string ack="ux0:data/CelestiaVita/voyager-"+phase+".ack";
        const auto started=sceKernelGetProcessTimeWide();
        unsigned frames=0;
        while(sceKernelGetProcessTimeWide()-started<90000000ULL){
            core.draw();
            if(calibrate){
                const GLenum caps[]={GL_DEPTH_TEST,GL_CULL_FACE,GL_LIGHTING,GL_TEXTURE_2D,GL_BLEND,GL_SCISSOR_TEST};
                GLboolean previous[6];
                for(unsigned i=0;i<6;++i){previous[i]=glIsEnabled(caps[i]);glDisable(caps[i]);}
                glDepthMask(GL_FALSE);
                glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
                glViewport(0,0,960,544);
                glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();glOrtho(0,960,544,0,-1,1);
                glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
                glColor4f(red,green,0,1);
                glBegin(GL_TRIANGLES);
                glVertex3f(0,0,0);glVertex3f(960,0,0);glVertex3f(0,544,0);
                glVertex3f(960,0,0);glVertex3f(960,544,0);glVertex3f(0,544,0);
                glEnd();
                glColor4f(1,1,1,1);
                glMatrixMode(GL_MODELVIEW);glPopMatrix();
                glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);
                glDepthMask(GL_TRUE);
                for(unsigned i=0;i<6;++i)if(previous[i])glEnable(caps[i]);else glDisable(caps[i]);
            }
            if(phase.compare(0,8,"overlay-")==0)ui.draw();
            vita::swap();
            if(++frames==3){
                vita::log(("LAB VOYAGER SCREEN READY "+phase).c_str());
                vita::flushLog();
            }
            if(frames>=3&&markerExists(ack.c_str()))return true;
            sceKernelDelayThread(33334);
        }
        vita::log(("LAB FAIL Voyager screenshot handshake "+phase).c_str());return false;
    };
    if(!hold("red",1,0)||!hold("green",0,1))return false;
    const char* overlayPhases[]={"overlay-object","overlay-camera","overlay-sidebar","overlay-info"};
    for(unsigned i=0;i<4;++i){ui.labOverlayPage(i);if(!hold(overlayPhases[i],-1,-1))return false;}
    ui.labOverlayPage(4);
    sim.setTime(2461386.1873);
    unsigned number=0;
    for(const char* path:{"Sol/Voyager 1","Sol/Voyager 2"}){
        ++number;
        if(!ui.labSelect(path,true))return false;
        for(unsigned k=0;k<65;++k)sim.update(0.1);
        auto obj=sim.getSelection();
        if(!obj.body()||!obj.body()->extant(sim.getTime())||obj.body()->getGeometry()==InvalidResource)return false;
        const double distance=astro::microLightYearsToKilometers((sim.getObserver().getPosition()-obj.getPosition(sim.getTime())).length());
        if(!std::isfinite(distance)||std::abs(distance-0.035)>0.0005)return false;
        const bool prior=obj.body()->isVisible();
        if(!prior)return false;
        const std::string id=std::to_string(number);
        if(!hold(id+"-visible",-1,-1))return false;
        obj.body()->setVisible(false);
        const bool hidden=hold(id+"-hidden",-1,-1);
        obj.body()->setVisible(prior);
        if(!hidden||!hold(id+"-repeat",-1,-1))return false;
        char msg[160];std::snprintf(msg,sizeof(msg),"LAB Voyager screenshot journey %s distance_m=%.3f",path,distance*1000);
        vita::log(msg);
    }
    renderer->setRenderFlags(flags);renderer->setLabelMode(labels);
    sim.setTime(savedTime);
    sim.setTrackedObject(Selection());
    core.vitaResetClock();
    vita::log("LAB Voyager screenshot stages complete");
    return true;
}
// Use the actual catalog handles: no duplicate GL texture or independent cache.
// Warm a small known working set before the first interactive frame.
void warmSolarTextures(Simulation& sim){
    const char* paths[]={"Sol/Earth","Sol/Earth/Moon","Sol/Jupiter","Sol/Jupiter/Io","Sol/Jupiter/Europa","Sol/Jupiter/Ganymede","Sol/Jupiter/Callisto","Sol/Mercury","Sol/Venus","Sol/Mars","Sol/Mars/Phobos","Sol/Mars/Deimos","Sol/Saturn","Sol/Saturn/Titan","Sol/Saturn/Enceladus","Sol/Saturn/Rhea","Sol/Saturn/Dione","Sol/Saturn/Tethys","Sol/Saturn/Iapetus","Sol/Uranus","Sol/Uranus/Ariel","Sol/Uranus/Umbriel","Sol/Uranus/Titania","Sol/Uranus/Oberon","Sol/Uranus/Miranda","Sol/Neptune","Sol/Neptune/Triton","Sol/Neptune/Proteus","Sol/Neptune/Larissa","Sol/Pluto","Sol/Pluto/Charon"};
    auto* manager=GetTextureManager();
    const auto start=sceKernelGetProcessTimeWide();
    unsigned loaded=0;
    for(const auto* path:paths){
        if(!vita::preloadBudgetAvailable()){vita::log("PRELOAD stopped at memory reserve");break;}
        auto sel=sim.findObjectFromPath(path);
        auto* body=sel.body();
        if(!body)continue;
        const auto before=sceKernelGetProcessTimeWide();
        auto warm=[&](const MultiResTexture& texture){
            const auto h=texture.tex[lores];
            if(h!=InvalidResource&&manager->find(h))++loaded;
        };
        const auto& surface=body->getSurface();
        warm(surface.baseTexture);warm(surface.nightTexture);warm(surface.overlayTexture);
        if(body->getAtmosphere())warm(body->getAtmosphere()->cloudTexture);
        if(body->getRings())warm(body->getRings()->texture);
        char msg[160];std::snprintf(msg,sizeof(msg),"PRELOAD body=%s elapsed_us=%llu",path,(unsigned long long)(sceKernelGetProcessTimeWide()-before));vita::log(msg);
    }
    glFinish();
    char msg[160];std::snprintf(msg,sizeof(msg),"PRELOAD complete handles=%u elapsed_us=%llu",loaded,(unsigned long long)(sceKernelGetProcessTimeWide()-start));vita::log(msg);
    vita::logMemory();
}
bool catalogTest(Simulation& sim){
    char msg[200];
    // Check that the complete binary star file has actually been loaded.
    FILE* f=std::fopen("data/stars.dat","rb");
    unsigned char h[14]{};
    if(!f){vita::log("LAB FAIL stellar file missing");return false;}
    const auto bytes=std::fread(h,1,sizeof(h),f);std::fclose(f);
    if(bytes!=sizeof(h)){vita::log("LAB FAIL stellar header");return false;}
    const unsigned expected=unsigned(h[10])|(unsigned(h[11])<<8)|(unsigned(h[12])<<16)|(unsigned(h[13])<<24);
    const unsigned actual=sim.getUniverse()->getStarCatalog()->size();
    snprintf(msg,sizeof(msg),"LAB stars expected_binary=%u loaded=%u",expected,actual);vita::log(msg);
    if(expected<90000||actual<expected){vita::log("LAB FAIL packaged stellar catalog");return false;}
    vita::log("LAB PASS packaged stellar catalog count");
    const double t=sim.getTime();
    if(!std::isfinite(t)){vita::log("LAB FAIL invalid time");return false;}
    for(const auto& p:planets){
        Selection sel=sim.findObjectFromPath(p.path);
        if(sel.empty()||!sel.body()||!(sel.radius()>0)||!std::isfinite(sel.radius())||(p.radius>0&&std::fabs(sel.radius()-p.radius)>0.1)){
            snprintf(msg,sizeof(msg),"LAB FAIL catalog %s radius %.6f expected %.6f",p.path,sel.empty()?0.0:sel.radius(),p.radius);
            vita::log(msg);return false;
        }
        const auto delta=sel.getPosition(t+1.0)-sel.getPosition(t);
        const double motion=delta.length();
        if(!std::isfinite(motion)||motion<=0.0){vita::log("LAB FAIL orbital motion");return false;}
        snprintf(msg,sizeof(msg),"LAB PASS catalog %s radius %.6f motion %.9g",p.path,sel.radius(),motion);
        vita::log(msg);
    }
    const Selection moon=sim.findObjectFromPath("Sol/Earth/Moon");
    if(moon.empty()||!moon.body()){vita::log("LAB FAIL Moon missing");return false;}
    vita::log("LAB PASS Moon");
    const char* bodies[]={"Sol/Jupiter/Io","Sol/Jupiter/Europa","Sol/Jupiter/Ganymede","Sol/Saturn/Titan","Sol/Neptune/Triton","Sol/Pluto/Charon","Sol/Ceres","Sol/Eris"};
    for(const char* path:bodies){
        Selection obj=sim.findObjectFromPath(path);
        if(obj.empty()||!obj.body()){snprintf(msg,sizeof(msg),"LAB FAIL object %s",path);vita::log(msg);return false;}
        snprintf(msg,sizeof(msg),"LAB PASS object %s",path);vita::log(msg);
    }
    // B29: verify real expanded catalog objects, including historical missions.
    // Do not force their existence outside the authored timeline.
    const char* added[]={
        "Sol/99942 Apophis","Sol/Earth/Moon/Apollo 10","Sol/Earth/Moon/Apollo 11",
        "Sol/Earth/Moon/Apollo 12","Sol/Earth/Moon/Apollo 14","Sol/Earth/Moon/Apollo 15",
        "Sol/Earth/Moon/Apollo 16","Sol/Earth/Moon/Apollo 17","Sol/Earth/Friendship 7",
        "Sol/Earth/Aurora 7","Sol/Earth/Gemini 3","Sol/Earth/Gemini 12",
        "Sol/Earth/Mir","Sol/Earth/Skylab","Sol/Saturn/Cassini",
        "Sol/Saturn/Titan/Huygens","Sol/Jupiter/Galileo","Sol/Jupiter/Galileo/Galileo Probe",
        "Sol/Voyager 1","Sol/Voyager 2"
    };
    for(const char* path:added){
        Selection obj=sim.findObjectFromPath(path);
        if(obj.empty()||!obj.body()||!(obj.radius()>0)||!std::isfinite(obj.radius())){
            snprintf(msg,sizeof(msg),"LAB FAIL expanded object %s",path);vita::log(msg);return false;
        }
        snprintf(msg,sizeof(msg),"LAB PASS expanded object %s",path);vita::log(msg);
    }
    const double scale=sim.getTimeScale();
    const bool paused=sim.getPauseState();
    sim.setPauseState(false);sim.setTimeScale(86400.0);
    sim.update(1.0);
    bool forward=std::fabs(sim.getTime()-(t+1.0))<0.0001;
    sim.setTimeScale(-86400.0);sim.update(1.0);
    bool backward=std::fabs(sim.getTime()-t)<0.0001;
    sim.setPauseState(true);sim.update(1.0);
    bool pause=std::fabs(sim.getTime()-t)<0.0001;
    sim.setPauseState(false);sim.setTime(t);sim.setTimeScale(scale);sim.setPauseState(paused);
    if(!(forward&&backward&&pause)){vita::log("LAB FAIL time controls");return false;}
    vita::log("LAB PASS time controls");return true;
}
bool selectPlanet(CelestiaCore& c,unsigned index){
    Simulation& sim=*c.getSimulation();
    Selection sel=sim.findObjectFromPath(planets[index].path);
    if(sel.empty()){vita::log("Planet selection unavailable");return false;}
    c.cancelScript();
    sim.setSelection(sel);
    sim.follow();
    sim.gotoSelection(2.0, Vec3f(0,1,0), ObserverFrame::ObserverLocal);
    c.flash(planets[index].path,2.0);
    return true;
}

class Logger final: public ProgressNotifier {
public: void update(const std::string& text) override { vita::log(text.c_str()); }
};
class ErrorLog final: public CelestiaCore::Alerter {
public: void fatalError(const std::string& text) override { vita::log(text.c_str()); }
};
// Simulation initialization is CPU-only (also exercised by lab.cpu).
// Keep every GL call on the main thread and join before renderer setup.
struct SimulationLoad {
    CelestiaCore* core;
    const std::string* config;
    Logger* progress;
    const std::vector<std::string>* extras;
    std::atomic<bool> done;
    bool ok;
    SimulationLoad(CelestiaCore* c,const std::string* f,Logger* p,const std::vector<std::string>* e)
        :core(c),config(f),progress(p),extras(e),done(false),ok(false){}
};
int simulationWorker(SceSize args,void* argp){
    SimulationLoad* task=*static_cast<SimulationLoad**>(argp);
    try{
        task->ok=task->core->initSimulation(task->config,task->extras,task->progress);
    }catch(const std::exception& e){vita::log(e.what());}
    catch(...){vita::log("B29: simulation worker exception");}
    task->done.store(true,std::memory_order_release);
    return 0;
}
bool loadSimulation(CelestiaCore& core,const std::string& config,Logger& progress,bool cpuLab){
    std::vector<std::string> extras;try{extras=vita::AddonManager::extraDirectories();}catch(...){vita::log("ADDON storage unavailable; base catalog only");}
    if(cpuLab)return core.initSimulation(&config,&extras,&progress);
    SimulationLoad task(&core,&config,&progress,&extras);
    SimulationLoad* arg=&task;
    SceUID thread=sceKernelCreateThread("CelestiaCatalogLoad",simulationWorker,0x10000100,1024*1024,0,0,nullptr);
    if(thread<0){
        vita::log("B29: worker unavailable; synchronous loading fallback");
        return core.initSimulation(&config,&extras,&progress);
    }
    if(sceKernelStartThread(thread,sizeof(arg),&arg)<0){
        sceKernelDeleteThread(thread);
        vita::log("B29: worker start failed; synchronous loading fallback");
        return core.initSimulation(&config,&extras,&progress);
    }
    vita::log("B29: simulation worker started");
    while(!task.done.load(std::memory_order_acquire)){
        vita::loadingDraw();
        sceKernelDelayThread(16000);
    }
    sceKernelWaitThreadEnd(thread,nullptr,nullptr);
    sceKernelDeleteThread(thread);
    vita::log("B29: simulation worker joined");
    return task.ok;
}
void key(CelestiaCore& c, uint32_t now,uint32_t old,uint32_t button,int k) {
    if((now&button)==(old&button))return;
    if(now&button)c.keyDown(k);else c.keyUp(k);
}
void command(CelestiaCore& c,uint32_t pressed,uint32_t button,char k){
    if(pressed&button)c.charEntered(k);
}
}
int main(){
    try {
    vita::beginLog();
    vita::log("=== Celestia Vita B29 startup ===");
    vita::initHardwareBudget();
    char clocks[200];
    std::snprintf(clocks,sizeof(clocks),"CLOCK_TARGET [CPU-bound] status=unmeasured cause=clock_profile cpu_mhz=%d gpu_mhz=%d target_cpu=500 target_gpu=222 automatic_overclock=0",scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency());
    vita::log(clocks);
    char heapMsg[100];
    std::snprintf(heapMsg,sizeof(heapMsg),"B29: configured newlib heap %u MiB",_newlib_heap_size_user/(1024u*1024u));
    vita::log(heapMsg);
    SceKernelFreeMemorySizeInfo mem{};
    mem.size=sizeof(mem);
    const int memResult=sceKernelGetFreeMemorySize(&mem);
    if(memResult>=0){
        char info[160];
        std::snprintf(info,sizeof(info),"B29: free user=%u MiB CDRAM=%u MiB phycont=%u MiB",
            (unsigned)mem.size_user/(1024u*1024u),
            (unsigned)mem.size_cdram/(1024u*1024u),
            (unsigned)mem.size_phycont/(1024u*1024u));
        vita::log(info);
    }else{
        vita::log("B29: system free-memory query unavailable");
    }
    if(chdir("app0:")!=0){vita::log("Cannot enter app0");return 1;}
    const bool cpuLab=markerExists("ux0:data/CelestiaVita/lab.cpu");
    if(!cpuLab&&!vita::start())return 1;
    vita::log("B29: constructing core");
    ErrorLog errors; Logger progress;
    std::unique_ptr<CelestiaCore> core(new CelestiaCore());
    vita::log("B29: core constructed");
    core->setAlerter(&errors);
    const std::string config("celestia.cfg");
    vita::log("B29: initSimulation begin");
    if(!loadSimulation(*core,config,progress,cpuLab)){if(!cpuLab)vita::loadingEnd();vita::log("Simulation init failed");return 2;}
    vita::log("B29: initSimulation OK");
    if(cpuLab){
        Simulation& sim=*core->getSimulation();
        sim.setTime(astro::TTtoTDB(astro::TAItoTT(astro::JDUTCtoTAI(2461383.5))));
        sim.update(0.0);
        if(!catalogTest(sim))return 6;
        for(unsigned i=0;i<planetCount;++i){
            if(!selectPlanet(*core,i))return 7;
            for(unsigned j=0;j<60;++j)sim.update(0.1);
            const Selection sel=sim.getSelection();
            const auto delta=sim.getObserver().getPosition()-sel.getPosition(sim.getTime());
            const double km=astro::microLightYearsToKilometers(delta.length());
            char msg[180];snprintf(msg,sizeof(msg),"CPU LAB %s distance %.3f km",planets[i].path,km);vita::log(msg);
            if(sel.empty()||!std::isfinite(km)||km<sel.radius()||km>sel.radius()*100.0){
                vita::log("CPU LAB FAIL navigation");return 8;
            }
        }
        vita::log("CPU LAB PASS all journeys");vita::flushLog();
        // No GL has been initialized and no graphical claims are made.
        return 0;
    }
    vita::loadingEnd();
    core->resize(960,544);
    vita::log("B29: resize OK, initRenderer begin");
    if(!core->initRenderer()){vita::log("Renderer init failed");return 3;}
    vita::log("B29: initRenderer OK");
    configureVoyagerExposure(*core->getSimulation());
    auto* renderer=core->getRenderer();
    renderer->setRenderFlags(renderer->getRenderFlags()|Renderer::ShowAtmospheres|Renderer::ShowGalaxies|Renderer::ShowGlobulars|Renderer::ShowNebulae|Renderer::ShowOpenClusters);
    renderer->setLabelMode(renderer->getLabelMode()|Renderer::OpenClusterLabels);
    vita::log("DSO_RENDER focused selected object only; complete catalog retained");
    auto* dso=core->getSimulation()->getUniverse()->getDSOCatalog();
    if(dso){char msg[120];std::snprintf(msg,sizeof(msg),"DSO_CATALOG loaded=%u milky_way=%d",dso->size(),int(dso->find("Milky Way")!=nullptr));vita::log(msg);}
    vita::updateClockZone(*core);
    vita::log("B29: core start begin");
    core->start(vita::currentTdb());
    vita::log("B29: core start OK");
    // Keep the original comet dust-tail rendering active after startup scripts.
    // Diagnostic masks are opt-in and never change the normal visual profile.
    auto flags=renderer->getRenderFlags()|Renderer::ShowCometTails;
    // GFX1: isolate base albedo on physical Vita, re-enable individual
    // optional passes at runtime under Advanced diagnostics.
    flags&=~(Renderer::ShowCloudMaps|Renderer::ShowNightMaps);
    vita::log("GFX1 no rockets; original 1.6.4 Earth RGBA8; night/cloud passes off initially");
    if(markerExists("ux0:data/CelestiaVita/no-atmosphere.enable")){flags&=~Renderer::ShowAtmospheres;vita::log("GRAPHICS_TEST atmosphere disabled");}
    renderer->setRenderFlags(flags);
    char renderMsg[160];std::snprintf(renderMsg,sizeof(renderMsg),"GRAPHICS_FLAGS mask=0x%08x comet_tails=%d",(unsigned)renderer->getRenderFlags(),int((renderer->getRenderFlags()&Renderer::ShowCometTails)!=0));vita::log(renderMsg);

    core->flash("START: menu | SELECT: catalog | L/R: objects",5.0);
    if(!vita::menuInit()){vita::log("FATAL: menu assets unavailable");return 9;}
    vita::NavigationUI ui(*core);
    auto* archive=core->getSimulation()->getUniverse()->getStarCatalog();
    if(archive->vitaArchiveCount()!=2472034){vita::log("FATAL: full star archive invalid");return 11;}
    vita::log("Simulation and renderer initialized");
    if(!markerExists("ux0:data/CelestiaVita/no-preload.enable"))warmSolarTextures(*core->getSimulation());
    else vita::log("PRELOAD disabled for A/B test");
    const bool lab=markerExists("ux0:data/CelestiaVita/lab.enable");
    const bool hubbleBench=!lab&&markerExists("ux0:data/CelestiaVita/hubble-bench.enable");
    const bool bench=!lab&&(hubbleBench||markerExists("ux0:data/CelestiaVita/benchmark.enable"));
    const char* benchCases[]={"Sol/Earth","Sol/Earth","Sol/Jupiter","Sol/Saturn","Sol/Neptune","Sol/Earth/ISS","Sol/Earth/Hubble","Halley","Via lactea","M31"};
    const char* benchLabels[]={"Earth_orbit","Earth_surface","Jupiter","Saturn","Neptune","ISS","Hubble","Halley","Milky_Way","M31"};
    const unsigned benchCount=hubbleBench?1u:sizeof(benchCases)/sizeof(benchCases[0]);
    if(hubbleBench){benchCases[0]="Sol/Earth/Hubble";benchLabels[0]="Hubble_35m";}
    unsigned benchIndex=0,benchBegin=0,benchMisses=0; bool benchActive=false,benchDone=false;
    uint64_t benchPreviousFrame=0;
    std::vector<uint64_t> benchSamples;benchSamples.reserve(300);
    uint64_t benchCPU=0,benchDraw=0,benchSwap=0,benchSync=0;bool measureLog=false;
    uint64_t previousFrame=0;std::vector<uint64_t> cadence;cadence.reserve(512);
    if(bench){core->getSimulation()->setTime(2461385.675);core->getSimulation()->setTimeScale(0.0);char msg[160];std::snprintf(msg,sizeof(msg),"BENCH start resolution=960x544 mips=%d depth_merge=%d",int(vita::offlineMipsEnabled()),int(vita::depthMergeEnabled()));vita::log(msg);}
    const bool limitLab=markerExists("ux0:data/CelestiaVita/limit-lab.enable");
    if(hubbleBench){char msg[120];std::snprintf(msg,sizeof(msg),"HUBBLE_BENCH mode=%d target_distance_m=35 uncapped=%d",vita::hubbleModelMode(),int(limitLab));vita::log(msg);}
    vita::initNeon(limitLab&&markerExists("ux0:data/CelestiaVita/neon-scalar.enable"));
    if(lab){
        FILE* f=std::fopen("app0:data/archive-test-id.txt","r");unsigned id=0;
        if(!f||std::fscanf(f,"%u",&id)!=1){if(f)std::fclose(f);vita::log("LAB FAIL archive test ID");return 11;}std::fclose(f);
        Star* extra=archive->find(id);if(!extra||!archive->vitaArchiveHas(id)||archive->find(id)!=extra){vita::log("LAB FAIL archive lookup");return 11;}
        vita::log("LAB PASS omitted star archive lookup");
        core->cancelScript();
        if(!catalogTest(*core->getSimulation()))return 6;
    }
    struct WorkerGuard { bool active; ~WorkerGuard(){if(active)vita::stopStarWorkers();} };
    // Native multicore is always attempted; CPU3 is optional and probed.
    WorkerGuard workers{true};
    vita::log("B29 scheduler=adaptive exact_star_cache=1 model_batching=1");
    const bool cpu3Trial=bench&&markerExists("ux0:data/CelestiaVita/bench-no-cpu3.enable");
    if(cpu3Trial)vita::log("BENCH CPU3 disabled; three user cores remain enabled");
    if(!vita::startStarWorkers(!cpu3Trial))vita::log("CPUPOOL unavailable; original serial path");
    const bool gpuSync=markerExists("ux0:data/CelestiaVita/gpu-sync.enable");
    vita::log(gpuSync?"DIAG GPU sync enabled (diagnostic only)":"DIAG GPU sync disabled");
    // One presentation throttle only: default 60 FPS software pacing, or
    // optional hardware VSync. Avoid sleeping after a blocking VBlank.
    const bool lowPower=!limitLab&&markerExists("ux0:data/CelestiaVita/fps30.enable");
    const bool useVsync=!limitLab&&!lowPower&&markerExists("ux0:data/CelestiaVita/vsync.enable");
    const unsigned targetFps=lowPower?30u:60u;
    const uint64_t frameBudgetUs=lowPower?33334u:16667u;
    vita::setPresentationVsync(useVsync);
    if(limitLab)vita::log("PACER target_fps=unlimited mode=hardware_lab");
    else {char msg[128];std::snprintf(msg,sizeof(msg),"PACER target_fps=%u budget_us=%llu mode=%s no_catchup=1",targetFps,(unsigned long long)frameBudgetUs,useVsync?"vsync":"sleep");vita::log(msg);}
    uint64_t windowStart=sceKernelGetProcessTimeWide(),sumInput=0,sumTick=0,sumDraw=0,sumSwap=0,sumSync=0,sumCache=0,peak=0;
    uint64_t sumWork=0,sumWait=0,peakWork=0;
    unsigned overBudget=0;
    unsigned sampled=0,menuFrames=0;uint64_t menuStart=0,menuPeak=0;
    vita::Input old{};
    bool first=true,menuEntered=false,frozenMenu=false;
    unsigned frames=0,labIndex=0;
    uint64_t previousInputTime=sceKernelGetProcessTimeWide();
    bool labFinished=false;
    unsigned deepIndex=0,deepStart=0,deepReady=0;
    bool deepDone=false,returning=false;
    DeepSkyObject* lastDrawDSO=nullptr;
    const Star* lastFocusStar=nullptr;
    bool focusInitialized=false;
    unsigned travelFrame=0,journeys=0,evicted=0;
    const bool cacheTrial=lab||markerExists("ux0:data/CelestiaVita/cache.enable");
    for(;;){
        const uint64_t frameStart=sceKernelGetProcessTimeWide();
        vita::diagnosticFrame(frames);
        if(cacheTrial){GetTextureManager()->setCacheFrame(frames);GetGeometryManager()->setCacheFrame(frames);}
        const vita::Input now=vita::poll();
        const float inputDt=(frameStart-previousInputTime)*0.000001f;
        previousInputTime=frameStart;
        ui.handle(now,old,frameStart,inputDt);
        old=now;
        if(ui.quitting())break;
        if(ui.paused()){
            if(measureLog){vita::setLogMeasurement(false);measureLog=false;benchSamples.clear();benchPreviousFrame=0;benchMisses=0;benchCPU=benchDraw=benchSwap=benchSync=0;}
            previousFrame=0;cadence.clear();
            // No tick or simulation update while the menu is open.
            if(ui.liveOverlay()){if(menuEntered){vita::releaseFrozenMenuBackground();menuEntered=frozenMenu=false;}core->draw();}
            else if(!menuEntered){core->draw();frozenMenu=vita::freezeMenuBackground();menuEntered=true;}
            else if(frozenMenu)vita::drawFrozenMenuBackground();else core->draw();
            ui.draw();
            if(ui.keyboardActive())vita::swapDialog();else vita::swap();
            core->vitaResetClock();
            const uint64_t work=sceKernelGetProcessTimeWide()-frameStart;
            if(work<33334)sceKernelDelayThread(33334-work);
            if(!menuFrames)menuStart=frameStart;
            ++menuFrames;menuPeak=menuPeak>work?menuPeak:work;
            if(menuFrames>=60){char msg[120];std::snprintf(msg,sizeof(msg),"MENU_PERF fps=%.2f peak_work_ms=%.3f",menuFrames*1000000.0/(sceKernelGetProcessTimeWide()-menuStart),menuPeak/1000.0);vita::log(msg);menuFrames=0;menuPeak=0;}
            windowStart=sceKernelGetProcessTimeWide();
            sampled=0;sumInput=sumTick=sumDraw=sumSync=sumSwap=sumCache=peak=0;
            sumWork=sumWait=peakWork=0;overBudget=0;
            continue;
        }
        if(menuEntered){benchPreviousFrame=0;vita::releaseFrozenMenuBackground();vita::reportRenderStages(frames);vita::reportModels(frames);menuEntered=frozenMenu=false;}
        menuFrames=0;menuPeak=0;
        if(bench&&!benchDone&&frames>=10&&!benchActive){
            if(benchIndex<benchCount)core->getSimulation()->setTime(benchIndex==7?2446470.5:2461385.675);
            if(benchIndex>=benchCount){benchDone=true;vita::log("BENCH complete");}
            else if(!ui.labSelect(benchCases[benchIndex],true)){char msg[160];std::snprintf(msg,sizeof(msg),"BENCH skip missing=%s",benchCases[benchIndex++]);vita::log(msg);}
            else{
                auto& sim=*core->getSimulation();
                // Earth surface follows the preceding Earth-orbit scenario.
                if(!hubbleBench&&benchIndex==1){sim.setTrackedObject(Selection());sim.geosynchronousFollow();sim.gotoSurface(5.0);}
                benchActive=true;benchBegin=frames;benchSamples.clear();benchPreviousFrame=0;benchMisses=0;benchCPU=benchDraw=benchSwap=benchSync=0;
                char msg[160];std::snprintf(msg,sizeof(msg),"BENCH scene=%s warmup_frames=180 sample_frames=300",benchLabels[benchIndex]);vita::log(msg);
            }
        }
        if(benchActive&&frames-benchBegin<180)core->getSimulation()->update(0.1);
        if(benchActive&&frames-benchBegin>=180&&!measureLog){vita::setLogMeasurement(true);measureLog=true;}
        if(lab&&!labFinished&&frames>=10){
            Simulation& sim=*core->getSimulation();
            if(travelFrame==0){
                if(!selectPlanet(*core,labIndex)){vita::log("LAB FAIL navigation selection");return 7;}
                travelFrame=frames;
                vita::log(planets[labIndex].path);
            }else{
                // Advance the original observer journey deterministically, but
                // still draw and swap each intervening frame.
                sim.update(0.1);
                if(frames-travelFrame>=30){
                    Selection sel=sim.getSelection();
                    const auto delta=sim.getObserver().getPosition()-sel.getPosition(sim.getTime());
                    double km=astro::microLightYearsToKilometers(delta.length());
                    char msg[160];
                    snprintf(msg,sizeof(msg),"LAB navigation %s distance_km=%.3f",planets[labIndex].path,km);
                    vita::log(msg);
                    if(sel.empty()||!std::isfinite(km)||km<sel.radius()||km>sel.radius()*100.0){vita::log("LAB FAIL navigation distance");return 8;}
                    vita::log("LAB PASS navigation");
                    travelFrame=0;
                    ++journeys; labIndex=(labIndex+1)%planetCount;
                    if(journeys==planetCount*2){labFinished=true;vita::log("LAB PASS all planet journeys");}
                }
            }
        }
        if(lab&&labFinished&&!deepDone){
            Simulation& sim=*core->getSimulation();
            if(deepStart==0){
                if(deepIndex<deepCount){
                    const auto& target=deepCases[deepIndex];
                    if(!ui.labSelect(target.name,deepIndex==0||deepIndex==2)){vita::log("LAB FAIL DSO selection");return 10;}
                    auto* d=sim.getSelection().deepsky();
                    if(!d||std::strcmp(d->getObjTypeName(),target.kind)!=0){vita::log("LAB FAIL DSO type");return 10;}
                    char msg[160];std::snprintf(msg,sizeof(msg),"LAB DSO begin index=%u name=%s type=%s",deepIndex,target.name,target.kind);vita::log(msg);
                }else{
                    if(!ui.labSelect("Sol/Earth",true)){vita::log("LAB FAIL return Earth");return 10;}
                    returning=true;vita::log("LAB DSO return Earth begin");
                }
                deepStart=frames;deepReady=0;
            }else if(deepReady==0){
                sim.update(0.1);
            }
        }
        if(first)vita::log("B29: first tick begin");
        const uint64_t tickStart=sceKernelGetProcessTimeWide();
        core->tick();
        const uint64_t drawStart=sceKernelGetProcessTimeWide();
        if(first)vita::log("B29: first draw begin");
        DeepSkyObject* selectedDSO=core->getSimulation()->getSelection().deepsky();
        const bool dsoChanged=selectedDSO!=lastDrawDSO;
        if(dsoChanged&&selectedDSO)vita::log("DSO_FRAME first draw begin");
        vita::dsoSprites=0;
        const Star* focusStar=core->getSimulation()->getSelection().star();
        if(!focusInitialized||focusStar!=lastFocusStar){archive->vitaArchiveFocus(focusStar);lastFocusStar=focusStar;focusInitialized=true;}
        core->draw();
        if(dsoChanged&&selectedDSO)vita::log("DSO_FRAME first draw OK");
        lastDrawDSO=selectedDSO;
        vita::glCheckpoint("draw_complete");
        const uint64_t syncStart=sceKernelGetProcessTimeWide();
        if(gpuSync)glFinish();
        const uint64_t swapStart=sceKernelGetProcessTimeWide();
        if(first)vita::log("B29: first draw OK, swap begin");
        vita::swap();
        const uint64_t cacheStart=sceKernelGetProcessTimeWide();
        vita::glCheckpoint("swap_complete");
        if(first){vita::log("B29: first frame OK");first=false;
            if(lab){core->draw();if(vita::freezeMenuBackground()){vita::drawFrozenMenuBackground();vita::releaseFrozenMenuBackground();vita::log("LAB MENU snapshot exercised");}else vita::log("LAB MENU snapshot fallback");if(!ui.selfTest()){vita::log("LAB FAIL menu/control self-test");return 9;}vita::swap();if(!voyagerVisualTest(*core,ui)){vita::log("LAB FAIL Voyager screenshot stages");return 9;}}
        }
        ++frames;
        if(lab&&labFinished&&!deepDone&&deepStart){
            Simulation& sim=*core->getSimulation();
            if(!deepReady&&frames-deepStart>=90){
                const Selection sel=sim.getSelection();
                const double km=astro::microLightYearsToKilometers((sim.getObserver().getPosition()-sel.getPosition(sim.getTime())).length());
                const double ratio=km/sel.radius();
                if(returning){
                    if(!sel.body()||!std::isfinite(ratio)||ratio<4.8||ratio>5.2){vita::log("LAB FAIL DSO return distance");return 10;}
                    Selection sun=sim.findObjectFromPath("Sol");
                    if(sun.empty()){vita::log("LAB FAIL illuminated return star");return 10;}
                    Vec3d light=sun.getPosition(sim.getTime())-sel.getPosition(sim.getTime());
                    Vec3d view=sim.getObserver().getPosition()-sel.getPosition(sim.getTime());
                    const double phase=(light*view)/(light.length()*view.length());
                    if(!std::isfinite(phase)||phase<0.95||sim.getTrackedObject()!=sel){vita::log("LAB FAIL illuminated tracking");return 10;}
                    char phaseMsg[100];std::snprintf(phaseMsg,sizeof(phaseMsg),"LAB PASS illuminated tracking cos_phase=%.6f",phase);vita::log(phaseMsg);
                }else if(!sel.deepsky()||!std::isfinite(ratio)||ratio<3.8||ratio>4.2||(deepCases[deepIndex].sprites&&vita::dsoSprites==0)){
                    char msg[160];std::snprintf(msg,sizeof(msg),"LAB FAIL DSO render/navigation index=%u ratio=%.6f sprites=%u",deepIndex,ratio,vita::dsoSprites);vita::log(msg);return 10;
                }
                deepReady=frames;
                char msg[160];std::snprintf(msg,sizeof(msg),"LAB DSO READY index=%u ratio=%.6f sprites=%u",deepIndex,ratio,vita::dsoSprites);vita::log(msg);
            }
            // Hold the arrived scene for host screenshot and sustained render validation.
            if(deepReady&&frames-deepReady>=180){
                if(!returning&&deepCases[deepIndex].sprites&&vita::dsoSprites==0){vita::log("LAB FAIL DSO sprites disappeared");return 10;}
                char msg[120];std::snprintf(msg,sizeof(msg),"LAB PASS DSO index=%u sustained_frames=180 sprites=%u",deepIndex,vita::dsoSprites);vita::log(msg);
                if(returning){deepDone=true;vita::log("LAB PASS all deep sky journeys and return Earth");}
                else{++deepIndex;deepStart=0;deepReady=0;}
            }
        }
        if(cacheTrial&&frames%60==0){
            glFinish();
            unsigned n=GetGeometryManager()->evictIdle(frames,180)+GetTextureManager()->evictIdle(frames,180);
            evicted+=n;
            char msg[120];std::snprintf(msg,sizeof(msg),"CACHE reclaimed=%u total=%u",n,evicted);vita::log(msg);
        }
        const uint64_t workEnd=sceKernelGetProcessTimeWide();
        const uint64_t workUs=workEnd-frameStart;
        if(workUs>frameBudgetUs)++overBudget;
        if(workUs>peakWork)peakWork=workUs;
        // No busy wait; return the remaining CPU budget to the scheduler.
        // Recheck the clock in case a delay returns early.
        uint64_t nowUs=workEnd;
        while(!limitLab&&!useVsync&&nowUs-frameStart<frameBudgetUs){
            const uint64_t remaining=frameBudgetUs-(nowUs-frameStart);
            if(sceKernelDelayThread(static_cast<SceUInt>(remaining))<0)break;
            nowUs=sceKernelGetProcessTimeWide();
        }
        const uint64_t frameEnd=sceKernelGetProcessTimeWide();
        sumWork+=workUs;sumWait+=frameEnd-workEnd;
        if(benchActive&&frames-benchBegin>180){
            if(hubbleBench){
                auto& sim=*core->getSimulation();const auto sel=sim.getSelection();
                const double m=1000.0*astro::microLightYearsToKilometers((sim.getObserver().getPosition()-sel.getPosition(sim.getTime())).length());
                if(!std::isfinite(m)||std::abs(m-35.0)>0.5){vita::setLogMeasurement(false);measureLog=false;vita::log("BENCH FAIL Hubble distance outside 35m +/-0.5m");benchDone=true;benchActive=false;continue;}
            }
            if(benchPreviousFrame){benchSamples.push_back(frameStart-benchPreviousFrame);if(workUs>frameBudgetUs)++benchMisses;benchCPU+=syncStart-frameStart;benchDraw+=syncStart-drawStart;benchSwap+=cacheStart-swapStart;benchSync+=swapStart-syncStart;}
            benchPreviousFrame=frameStart;
            if(benchSamples.size()==300){
                std::sort(benchSamples.begin(),benchSamples.end());uint64_t total=0,slow=0;
                for(auto v:benchSamples)total+=v;
                for(unsigned i=297;i<300;++i)slow+=benchSamples[i];
                char msg[300];std::snprintf(msg,sizeof(msg),"BENCH_RESULT scene=%s frames=300 fps=%.3f low1=%.3f p95_ms=%.3f p99_ms=%.3f peak_ms=%.3f over_budget=%u",benchLabels[benchIndex],300000000.0/total,3000000.0/slow,benchSamples[284]/1000.0,benchSamples[296]/1000.0,benchSamples.back()/1000.0,benchMisses);vita::log(msg);vita::logMemory();
                char phases[200];std::snprintf(phases,sizeof(phases),"BENCH_PHASE scene=%s cpu_submit_ms=%.3f draw_ms=%.3f swap_ms=%.3f gpu_sync_ms=%.3f",benchLabels[benchIndex],benchCPU/300000.0,benchDraw/300000.0,benchSwap/300000.0,benchSync/300000.0);vita::log(phases);
                vita::setLogMeasurement(false);measureLog=false;benchActive=false;++benchIndex;
            }
        }
        if(previousFrame){const uint64_t delta=frameStart-previousFrame;if(cadence.size()<512)cadence.push_back(delta);else cadence[sampled%512]=delta;}
        previousFrame=frameStart;
        ++sampled;
        sumInput+=tickStart-frameStart;sumTick+=drawStart-tickStart;sumDraw+=syncStart-drawStart;
        sumSync+=swapStart-syncStart;sumSwap+=cacheStart-swapStart;sumCache+=workEnd-cacheStart;
        const uint64_t elapsed=frameEnd-frameStart;if(elapsed>peak)peak=elapsed;
        if(frameEnd-windowStart>=2000000&&sampled){
            char msg[400];const double div=1000.0*sampled;
            std::snprintf(msg,sizeof(msg),"PERF frames=%u count=%u fps=%.2f input_ms=%.3f tick_ms=%.3f draw_submit_ms=%.3f gpu_sync_ms=%.3f swap_ms=%.3f cache_ms=%.3f peak_frame_ms=%.3f cpu_mhz=%d gpu_mhz=%d bus_mhz=%d",frames,sampled,sampled*1000000.0/(frameEnd-windowStart),sumInput/div,sumTick/div,sumDraw/div,sumSync/div,sumSwap/div,sumCache/div,peak/1000.0,scePowerGetArmClockFrequency(),scePowerGetGpuClockFrequency(),scePowerGetBusClockFrequency());
            vita::log(msg);
            if(!cadence.empty()){
                std::sort(cadence.begin(),cadence.end());
                const size_t n=cadence.size();
                const double p95=cadence[(95*n+99)/100-1]/1000.0,p99=cadence[(99*n+99)/100-1]/1000.0;
                std::snprintf(msg,sizeof(msg),"PERF_TAIL frames=%u samples=%u p95_ms=%.3f p99_ms=%.3f peak_ms=%.3f cpu_submit_ms=%.3f swap_ms=%.3f",frames,(unsigned)n,p95,p99,cadence.back()/1000.0,(sumInput+sumTick+sumDraw)/div,sumSwap/div);vita::log(msg);
                cadence.clear();
            }
            std::snprintf(msg,sizeof(msg),"PACER frames=%u count=%u target=%u work_ms=%.3f sleep_ms=%.3f peak_work_ms=%.3f over_budget=%u",frames,sampled,limitLab?0u:targetFps,sumWork/div,sumWait/div,peakWork/1000.0,overBudget);
            vita::log(msg);
            const uint64_t cpu=sumInput+sumTick, submit=sumDraw, present=sumSync+sumSwap;
            const uint64_t budget=frameBudgetUs*sampled;
            const bool late=sumWork>budget;
            // Draw and swap wall times can include driver waits. Never infer GPU saturation from them.
            const char* status=late&&cpu>=submit&&cpu>=present?"suspected":"not_established";
            const char* cause=late&&cpu>=submit&&cpu>=present?"main_input_tick_wall_time":(!late?"within_average_frame_budget":"driver_or_other_wall_time");
            std::snprintf(msg,sizeof(msg),"BOTTLENECK [CPU-bound] status=%s cause=%s main_logic_us=%llu submit_us=%llu present_us=%llu budget_us=%llu over_budget_frames=%u [GPU-bound] status=unmeasured [bandwidth-bound] status=unmeasured",status,cause,(unsigned long long)cpu,(unsigned long long)submit,(unsigned long long)present,(unsigned long long)budget,overBudget);
            vita::log(msg);
            vita::reportRenderStages(frames);
            vita::reportModels(frames);
            vita::logMemory();
            const Selection sel=core->getSimulation()->getSelection();
            if(!sel.empty()){
                Simulation& sim=*core->getSimulation();
                const double km=astro::microLightYearsToKilometers((sim.getObserver().getPosition()-sel.getPosition(sim.getTime())).length());
                std::snprintf(msg,sizeof(msg),"VIEW frame=%u object=%s distance_km=%.9g radius_km=%.9g time_jd=%.9f",frames,sel.getName().c_str(),km,sel.radius(),sim.getTime());
                vita::log(msg);
            }
            windowStart=sceKernelGetProcessTimeWide();sampled=0;
            sumInput=sumTick=sumDraw=sumSync=sumSwap=sumCache=peak=0;
            sumWork=sumWait=peakWork=0;overBudget=0;
        }
        if(frames%60==0){
            char msg[100];snprintf(msg,sizeof(msg),"HEARTBEAT frames=%u",frames);vita::log(msg);
        }
    }
    if(measureLog)vita::setLogMeasurement(false);
    if(workers.active){vita::stopStarWorkers();workers.active=false;}
    vita::menuEnd();
    core.reset();
    vita::finish();
    return 0;
    } catch(const std::exception& e) { vita::log(e.what()); vita::flushLog();return 4; }
      catch(...) { vita::log("B29: unknown C++ exception"); vita::flushLog();return 5; }
}
