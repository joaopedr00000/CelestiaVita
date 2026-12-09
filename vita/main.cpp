// SPDX-License-Identifier: GPL-2.0-or-later
// Frontend for the original Celestia 1.6.4 core.
#include "platform.h"
#include <celestia/celestiacore.h>
#include <celengine/astro.h>
#include <ctime>
#include <cstdlib>
#include <unistd.h>
#include <memory>
#include <string>
#include <new>
#include <exception>

// Reserve a dedicated CPU heap for the star/deep-sky catalog and Lua.
extern "C" { unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u; }

namespace {
class Logger final: public ProgressNotifier {
public: void update(const std::string& text) override { vita::log(text.c_str()); }
};
class ErrorLog final: public CelestiaCore::Alerter {
public: void fatalError(const std::string& text) override { vita::log(text.c_str()); }
};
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
    vita::log("=== Celestia Vita B02 startup ===");
    if(chdir("app0:")!=0){vita::log("Cannot enter app0");return 1;}
    if(!vita::start())return 1;
    vita::log("B02: constructing core");
    ErrorLog errors; Logger progress;
    std::unique_ptr<CelestiaCore> core(new CelestiaCore());
    vita::log("B02: core constructed");
    core->setAlerter(&errors);
    const std::string config("celestia.cfg");
    vita::log("B02: initSimulation begin");
    if(!core->initSimulation(&config,nullptr,&progress)){vita::log("Simulation init failed");return 2;}
    vita::log("B02: initSimulation OK");
    core->resize(960,544);
    vita::log("B02: resize OK, initRenderer begin");
    if(!core->initRenderer()){vita::log("Renderer init failed");return 3;}
    vita::log("B02: initRenderer OK");
    core->setTimeZoneBias(0);
    core->setTimeZoneName("UTC");
    vita::log("B02: core start begin");
    core->start(astro::TTtoTDB(astro::TAItoTT(astro::JDUTCtoTAI(double(std::time(nullptr))/86400.0+2440587.5))));
    vita::log("B02: core start OK");
    core->flash("Cross: go to | Square: center | Triangle: follow | Select+Start: quit",5.0);
    vita::log("Simulation and renderer initialized");
    vita::Input old{};
    bool first=true;
    for(;;){
        const vita::Input now=vita::poll();
        uint32_t pressed=now.buttons&~old.buttons;
        if((now.buttons&(vita::Select|vita::Start))==(vita::Select|vita::Start))break;
        key(*core,now.buttons,old.buttons,vita::Up,CelestiaCore::Key_Up);
        key(*core,now.buttons,old.buttons,vita::Down,CelestiaCore::Key_Down);
        key(*core,now.buttons,old.buttons,vita::Left,CelestiaCore::Key_Left);
        key(*core,now.buttons,old.buttons,vita::Right,CelestiaCore::Key_Right);
        key(*core,now.buttons,old.buttons,vita::L,CelestiaCore::Key_End);
        key(*core,now.buttons,old.buttons,vita::R,CelestiaCore::Key_Home);
        if(now.buttons&vita::Select){
            command(*core,pressed,vita::Cross,'l');
            command(*core,pressed,vita::Circle,'k');
            command(*core,pressed,vita::Square,'j');
            command(*core,pressed,vita::Triangle,' ');
        }else{
            command(*core,pressed,vita::Cross,'g');
            command(*core,pressed,vita::Circle,27);
            command(*core,pressed,vita::Square,'c');
            command(*core,pressed,vita::Triangle,'f');
        }
        command(*core,pressed,vita::Start,'h');
        if(now.lx!=0||now.ly!=0)core->mouseMove(now.lx*6.0f,now.ly*6.0f,CelestiaCore::LeftButton);
        if(now.rx!=0||now.ry!=0)core->mouseMove(now.rx*5.0f,now.ry*5.0f,CelestiaCore::RightButton);
        if(now.touching&&!old.touching)core->mouseButtonDown(now.x,now.y,CelestiaCore::LeftButton);
        if(now.touching&&old.touching)core->mouseMove(now.x-old.x,now.y-old.y,CelestiaCore::LeftButton);
        if(!now.touching&&old.touching)core->mouseButtonUp(old.x,old.y,CelestiaCore::LeftButton);
        old=now;
        if(first)vita::log("B02: first tick begin");
        core->tick();
        if(first)vita::log("B02: first draw begin");
        core->draw();
        if(first)vita::log("B02: first draw OK, swap begin");
        vita::swap();
        if(first){vita::log("B02: first frame OK");first=false;}
    }
    core.reset();
    vita::finish();
    return 0;
    } catch(const std::exception& e) { vita::log(e.what()); return 4; }
      catch(...) { vita::log("B02: unknown C++ exception"); return 5; }
}
