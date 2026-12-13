// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "platform.h"
#include "addon_manager.h"
#include "rocket_physics.h"
#include "rocket_hangar.h"
#include <celengine/univcoord.h>
#include <celengine/selection.h>
#include <celestia/celestiacore.h>
#include <string>
#include <vector>
namespace vita {
class NavigationUI {
public:
    explicit NavigationUI(CelestiaCore&);
    bool handle(const Input&,const Input&,uint64_t,float);
    void draw();
    void advanceFlight(float);
    void drawFlight();
    bool paused()const{return page!=None;}
    bool liveOverlay()const{return page==Overlay;}
    void labOverlayPage(unsigned);
    bool quitting()const{return quit;}
    bool keyboardActive()const{return imeActive;}
    bool selfTest();
    bool labSelect(const char* name,bool follow=false);
private:
    enum Page {None,Overlay,Sidebar,Info,Camera,Speed,Subsystem,Scripts,Addons,AddonStore,AddonDetail,AddonTransfer,AddonRestart,OnlineHub,OnlineContent,Guides,GuideSteps,Eclipses,EclipseResults,Pause,Catalog,Objects,Search,Results,Favorites,Settings,Navigation,Controls,Remap,Capture,Restore,Language,Advanced,Logs,About,Exit,RocketSelect,RocketModels};
    CelestiaCore& core;
    bool rocketActive=false,rocketOldPause=false;
    unsigned rocketProfile=0,rocketTarget=0,hangarProfile=0;
    bool rocketThird=false,rocketDownload=false;
    std::vector<hangar::Asset> hangarAssets;
    double rocketOldScale=1;
    flight::State rocket;
    UniversalCoord rocketOrigin;
    std::vector<Selection> rocketBodies;
    flight::BodySample rocketSamples[13];
    Input rocketInput{};
    void startFlight(unsigned);
    void endFlight();
    void sampleFlight(double);
    bool flightInput(const Input&,uint32_t,float);
    Page page=None, catalogBack=Pause, controlsBack=Settings, searchBack=Catalog;
    bool imeActive=false;
    uint16_t imeTitle[64]={},imeInitial[65]={},imeText[65]={};
    unsigned remapIndex=0;
    uint32_t bindings[11]={Up,Down,Left,Right,Cross,Circle,Square,Triangle,L,R,Select};
    void beginSearch();
    void pollSearch();
    void resetBindings();
    uint32_t mapped(uint32_t) const;
    std::string bindingName(unsigned) const;
    unsigned row=0,category=0,objectIndex=0,lang=0,letter=0;
    unsigned menuFirst=0,menuTouchId=0;
    bool menuTouch=false,menuDrag=false;
    float menuStartY=0,menuStartX=0,menuCarry=0;
    void keepRowVisible(unsigned count);
    bool objectMode=true;
    uint64_t inputTime=0,modeToastUntil=0;
    void pinchView(float);
    void prepareOrbit();
    void setObjectMode(bool);
    void moveView(float,float);
    void openWeb(const std::string&);
    void exportView();
    void findEclipses(bool);
    std::vector<std::string> scriptFiles, addonFiles, eclipseRows;
    std::vector<double> eclipseTimes;
    Page addonBack=Sidebar;
    AddonManager addon;
    bool addonInput=false;
    std::string addonStatus;
    Page onlineBack=OnlineHub;
    AddonManager::Job lastOnline=AddonManager::Idle;
    unsigned guideIndex=0;
    bool autoUpdates=false,autoUpdateAttempted=false,autoUpdateJob=false;
    uint64_t updateBootTime=0;
    void toggleAutoUpdates();
    void showOnline(AddonManager::Job,const std::string& id="",Page back=OnlineHub);
    void showGuideStep(unsigned);
    void startAddonJob(AddonManager::Job,const std::string& id="");
    void beginAddonInput();
    bool goAfterSearch=false;
    Page favoritesBack=Pause, settingsBack=Pause;
    bool savedPause=false,quit=false,showFPS=false,invX=false,invY=false;
    float sensitivity=1,zoomSensitivity=1,touchSensitivity=1;
    uint64_t triangleStart=0,tapTime=0;
    bool triangleLong=false,touchMoved=false,touchPinched=false,selectChord=false,autoLanguage=true;
    float touchStartX=0,touchStartY=0,tapX=0,tapY=0;
    std::string query;
    std::vector<std::string> matches,favorites,logLines;
    mutable std::vector<std::string> catalogLists[9];
    mutable bool catalogReady[9]={};
    mutable unsigned starPage=0,starPageCached=~0u;
    Selection resolve(const std::string&) const;
    std::string tr(const char*,const char*)const;
    const std::vector<std::string>& objects()const;
    std::vector<std::string> rows()const;
    std::string title()const;
    std::string footer()const;
    void open(Page);
    void close();
    void back();
    void activate();
    void choose(const std::string&);
    void cycle(int);
    void zoom(float);
    void go();
    void track();
    void synchronizeClock();
    bool localClock=true;
    void surface();
    void readFavorites();
    void saveFavorite();
    void readPrefs();
    void savePrefs();
    void search();
};
}
