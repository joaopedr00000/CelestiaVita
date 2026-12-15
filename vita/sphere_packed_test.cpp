// SPDX-License-Identifier: GPL-2.0-or-later
#include "sphere_packed.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
int main(){
    static uint16_t indices[vita::SphereMaxIndices];
    for(unsigned r=1;r<=64;r*=2)for(unsigned s=1;s<=128;s*=2){
        const unsigned n=vita::sphereTriangleIndices(r,s,indices,vita::SphereMaxIndices);
        assert(n==r*s*6);
        unsigned k=0;
        for(unsigned i=0;i<r;++i)for(unsigned j=0;j<s;++j){
            const unsigned a=i*(s+1)+j,b=a+s+1;
            const unsigned expected[]={a,b,a+1,a+1,b,b+1};
            for(unsigned v:expected){assert(indices[k++]==v);assert(v<(r+1)*(s+1));}
        }
        assert(k==n);
    }
    assert(!vita::sphereTriangleIndices(0,128,indices,vita::SphereMaxIndices));
    assert(!vita::sphereTriangleIndices(64,129,indices,vita::SphereMaxIndices));
    assert(!vita::sphereTriangleIndices(64,128,indices,1));
    float cp[256],sp[256],ct[512],st[512];
    for(unsigned i=0;i<256;++i){cp[i]=std::cos(i*.01f);sp[i]=std::sin(i*.01f);}
    for(unsigned i=0;i<512;++i){ct[i]=std::cos(i*.02f);st[i]=std::sin(i*.02f);}
    static float xyz[vita::SphereMaxVertices*3],uv[vita::SphereMaxVertices*2];
    static float serialXYZ[vita::SphereMaxVertices*3],serialUV[vita::SphereMaxVertices*2];
    vita::SphereRows p={cp,sp,ct,st,xyz,uv,3,7,2,64,128,4,.9f,.8f,.001f,.002f};
    const unsigned jobs=(p.rings+4)/4;
    std::vector<std::thread> threads;
    for(unsigned lane=0;lane<3;++lane)threads.emplace_back([&,lane](){for(unsigned j=lane;j<jobs;j+=3)vita::sphereRowsTask(&p,j);});
    for(auto& t:threads)t.join();
    auto q=p;q.xyz=serialXYZ;q.uv=serialUV;q.rowsPerJob=65;
    vita::sphereRowsTask(&q,0);
    assert(!std::memcmp(xyz,serialXYZ,sizeof(xyz)));assert(!std::memcmp(uv,serialUV,sizeof(uv)));
    for(unsigned i=0;i<=p.rings;++i)for(unsigned j=0;j<=p.slices;++j){
        const unsigned k=i*(p.slices+1)+j,phi=3+i*2,theta=7+j*2;
        assert(xyz[k*3]==cp[phi]*ct[theta]);assert(xyz[k*3+1]==sp[phi]);assert(xyz[k*3+2]==cp[phi]*st[theta]);
        assert(uv[k*2]==p.u0-theta*p.du);assert(uv[k*2+1]==p.v0-phi*p.dv);
    }
    p.uv=nullptr;vita::sphereRowsTask(&p,0);
    std::puts("PERF60 packed rows, winding, bounds and parallel equivalence PASS");
}
