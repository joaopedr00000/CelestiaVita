// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace vita {
constexpr uint32_t MiB=1024u*1024u, MainTarget=381u*MiB, VmemTarget=112u*MiB;
constexpr uint32_t MainReserve=32u*MiB, VmemReserve=4u*MiB;
inline uint32_t growRequest(uint32_t total){
    if(!total||total>=MainTarget)return 0;
    // Never ask for more than the documented maximum. MiB-aligned requests.
    return ((MainTarget-total)/MiB)*MiB;
}
inline uint32_t usedBytes(uint32_t total,uint32_t free){return free<=total?total-free:0;}
inline uint32_t poolThreshold(uint32_t available,uint32_t maxPool,uint32_t reserve){
    // Keep reserved space; cap the requested pool even on expanded systems.
    return available>maxPool?((available-maxPool)>reserve?available-maxPool:reserve):reserve;
}
inline bool textureFits(uint32_t w,uint32_t h,unsigned levels,uint64_t available){
    if(!w||!h||w>4096||h>4096||!levels||levels>13)return false;
    // Conservative RGBA8 bound including all levels and 256 KiB metadata/slack.
    uint64_t bytes=256u*1024u;
    for(unsigned i=0;i<levels;++i){bytes+=uint64_t(w)*h*4u;w=w>1?w/2:1;h=h>1?h/2:1;}
    return bytes<=available;
}
}
