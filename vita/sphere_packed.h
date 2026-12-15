// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
namespace vita {
constexpr unsigned SphereMaxRings=64, SphereMaxSlices=128;
constexpr unsigned SphereMaxVertices=(SphereMaxRings+1)*(SphereMaxSlices+1);
constexpr unsigned SphereMaxIndices=SphereMaxRings*SphereMaxSlices*6;
inline unsigned sphereTriangleIndices(unsigned rings,unsigned slices,uint16_t* out,unsigned capacity){
    if(!rings||!slices||rings>SphereMaxRings||slices>SphereMaxSlices||
       capacity<rings*slices*6||!out)return 0;
    unsigned k=0;
    for(unsigned i=0;i<rings;++i){
        const unsigned row=i*(slices+1);
        for(unsigned j=0;j<slices;++j){
            const unsigned a=row+j,b=a+slices+1;
            out[k++]=a;out[k++]=b;out[k++]=a+1;
            out[k++]=a+1;out[k++]=b;out[k++]=b+1;
        }
    }
    return k;
}
// CPU-only immutable inputs and disjoint output rows. No GL or allocation.
struct SphereRows {
    const float *cosPhi,*sinPhi,*cosTheta,*sinTheta;
    float *xyz,*uv;
    int phi0,theta0,step;
    unsigned rings,slices,rowsPerJob;
    float u0,v0,du,dv;
};
inline void sphereRowsTask(void* ptr,unsigned job){
    const SphereRows& p=*static_cast<const SphereRows*>(ptr);
    const unsigned begin=job*p.rowsPerJob;
    unsigned end=begin+p.rowsPerJob;
    if(end>p.rings+1)end=p.rings+1;
    for(unsigned i=begin;i<end;++i){
        const int phi=p.phi0+int(i)*p.step;
        const float cp=p.cosPhi[phi],sp=p.sinPhi[phi];
        const float v=p.v0-phi*p.dv;
        unsigned k=i*(p.slices+1);
        for(unsigned j=0;j<=p.slices;++j,++k){
            const int theta=p.theta0+int(j)*p.step;
            p.xyz[k*3]=cp*p.cosTheta[theta];
            p.xyz[k*3+1]=sp;
            p.xyz[k*3+2]=cp*p.sinTheta[theta];
            if(p.uv){p.uv[k*2]=p.u0-theta*p.du;p.uv[k*2+1]=v;}
        }
    }
}
}
