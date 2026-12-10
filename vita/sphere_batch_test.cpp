// SPDX-License-Identifier: GPL-2.0-or-later
#include "sphere_batch.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>
using Triangle=std::array<unsigned short,3>;
static void append(std::vector<Triangle>& dest,const std::vector<unsigned short>& idx){
    for(std::size_t i=2;i<idx.size();++i){
        auto a=idx[i-2],b=idx[i-1],c=idx[i];
        if(a==b||a==c||b==c)continue;
        if(i&1)dest.push_back({b,a,c});else dest.push_back({a,b,c});
    }
}
int main(){
    for(unsigned rings=1;rings<=64;++rings)for(unsigned slices=1;slices<=128;slices*=2){
        std::vector<unsigned short> joined,row;std::vector<Triangle> expected,actual;
        assert(vita::buildSphereStrip(rings,slices,joined));
        for(unsigned i=0;i<rings;++i){
            row.clear();
            for(unsigned j=0;j<=slices;++j){row.push_back(i*(slices+1)+j);row.push_back((i+1)*(slices+1)+j);}
            append(expected,row);
        }
        append(actual,joined);
        assert(expected==actual);
        assert(actual.size()==std::size_t(rings)*slices*2);
    }
    std::vector<unsigned short> bad;
    assert(!vita::buildSphereStrip(0,128,bad));
    assert(!vita::buildSphereStrip(128,256,bad));
    std::puts("PASS sphere strip topology and winding (512 shapes)");
}
