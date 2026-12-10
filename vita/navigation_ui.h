// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "platform.h"
#include <celestia/celestiacore.h>
#include <string>
#include <vector>
namespace vita {
class NavigationUI {
public:
    explicit NavigationUI(CelestiaCore&);
    bool handle(const Input&,const Input&,uint64_t,float);
    void draw();
    bool paused()const{return page!=None;}
    bool quitting()const{return quit;}
    bool selfTest();
    bool labSelect(const char* name,bool follow=false);
private:
    enum Page {None,Pause,Catalog,Objects,Search,Results,Favorites,Settings,Navigation,Controls,Language,Advanced,Logs,About,Exit};
    CelestiaCore& core;
    Page page=None, catalogBack=Pause;
    unsigned row=0,category=0,objectIndex=0,lang=0,letter=0;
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
