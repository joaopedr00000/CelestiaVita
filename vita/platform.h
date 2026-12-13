// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
namespace vita {
enum Button : uint32_t {
 Up=1u<<0, Down=1u<<1, Left=1u<<2, Right=1u<<3,
 Cross=1u<<4, Circle=1u<<5, Square=1u<<6, Triangle=1u<<7,
 L=1u<<8, R=1u<<9, Start=1u<<10, Select=1u<<11
};
struct Input { uint32_t buttons; float lx,ly,rx,ry; bool touching; float x,y; unsigned fingers,id,id2; float x2,y2; };
bool start();
bool loadingBegin();
void loadingDraw();
void loadingEnd();
Input poll();
void swap();
void swapDialog();
unsigned systemLanguage();
bool menuInit();
void menuPhoto(const std::string& filename);
void menuDraw(const std::string&,const std::vector<std::string>&,unsigned,const std::string&,unsigned first, unsigned style=0, bool objectMode=true, const std::string& detail="");
void menuEnd();
bool loadRocketModel(const std::string& root,const std::string& file);
bool rocketModelReady();
void loadRocketFallback(unsigned profile);
void clearRocketModel();
void drawRocketModel();
bool freezeMenuBackground();
void drawFrozenMenuBackground();
void releaseFrozenMenuBackground();
bool offlineMipsEnabled();
bool depthMergeEnabled();
void finish();
void log(const char*);
void beginLog();
void flushLog();
std::vector<std::string> diagnosticLogRows();
void diagnosticFrame(unsigned frame);
void glCheckpoint(const char* phase);
bool traceRender();
int hubbleModelMode();
void setLogMeasurement(bool active);
void logMemory();
bool preloadBudgetAvailable();
bool startStarWorkers(bool allowFourth);
void stopStarWorkers();
}
