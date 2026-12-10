// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <vector>
namespace vita {
// Join the original row strips with two degenerate indices per boundary.
// Each row has even length, so winding parity is preserved.
inline bool buildSphereStrip(unsigned rings,unsigned slices,std::vector<unsigned short>& out){
    if(!rings||!slices||rings>128||slices>256)return false;
    const std::size_t vertices=std::size_t(rings+1)*(slices+1);
    const std::size_t count=std::size_t(rings)*2*(slices+1)+2*(rings-1);
    if(vertices>65536||count>32768)return false;
    out.clear();out.reserve(count);
    for(unsigned i=0;i<rings;++i){
        const unsigned base=i*(slices+1);
        if(i){out.push_back(out.back());out.push_back(static_cast<unsigned short>(base));}
        for(unsigned j=0;j<=slices;++j){
            out.push_back(static_cast<unsigned short>(base+j));
            out.push_back(static_cast<unsigned short>(base+slices+1+j));
        }
    }
    return out.size()==count;
}
}
