// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <psp2/rtc.h>
#include <celestia/celestiacore.h>
#include <celengine/astro.h>
#include <ctime>
#include <cstdio>
namespace vita {
inline double currentTdb(){
    return astro::TTtoTDB(astro::TAItoTT(astro::JDUTCtoTAI(double(std::time(nullptr))/86400.0+2440587.5)));
}
inline void updateClockZone(CelestiaCore& core,bool local=true){
    int offset=0;
    SceRtcTick utc{},zone{};
    if(local&&sceRtcGetCurrentTick(&utc)>=0&&sceRtcConvertUtcToLocalTime(&utc,&zone)>=0){
        const long long us=static_cast<long long>(zone.tick)-static_cast<long long>(utc.tick);
        if(us>=-50400000000LL&&us<=50400000000LL)offset=int(us/1000000);
    }
    char label[32];
    if(offset==0)std::snprintf(label,sizeof(label),"UTC");
    else{const int a=offset<0?-offset:offset;std::snprintf(label,sizeof(label),"UTC%c%02d:%02d",offset<0?'-':'+',a/3600,(a%3600)/60);}
    core.setTimeZoneBias(offset);core.setTimeZoneName(label);
}
}
