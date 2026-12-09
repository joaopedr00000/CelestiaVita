// SPDX-License-Identifier: GPL-2.0-or-later
#include "neon_lab.h"
#include <arm_neon.h>
#include <psp2/kernel/processmgr.h>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
namespace vita {
void log(const char*);
namespace {
bool useDistance=false,useMesh=false;
volatile float sink=0;
__attribute__((noinline,optimize("no-tree-vectorize"))) void distanceScalar(float ox,float oy,float oz,const float* x,const float* y,const float* z,float* out){
    for(unsigned i=0;i<4;++i){float a=x[i]-ox,b=y[i]-oy,c=z[i]-oz;out[i]=std::sqrt((a*a+b*b)+c*c);}
}
__attribute__((noinline,optimize("no-tree-vectorize"))) void meshScalar(float cp,float sp,const float* ct,const float* st,const float* theta,float u0,float du,float v,float* out){
    for(unsigned i=0;i<4;++i){out[5*i]=cp*ct[i];out[5*i+1]=sp;out[5*i+2]=cp*st[i];out[5*i+3]=u0-theta[i]*du;out[5*i+4]=v;}
}
}
__attribute__((noinline)) void distance4(float ox,float oy,float oz,const float* x,const float* y,const float* z,float* out){
    const float32x4_t a=vsubq_f32(vld1q_f32(x),vdupq_n_f32(ox));
    const float32x4_t b=vsubq_f32(vld1q_f32(y),vdupq_n_f32(oy));
    const float32x4_t c=vsubq_f32(vld1q_f32(z),vdupq_n_f32(oz));
    const float32x4_t sq=vaddq_f32(vaddq_f32(vmulq_f32(a,a),vmulq_f32(b,b)),vmulq_f32(c,c));
    float s[4];vst1q_f32(s,sq);
    // Keep accurate scalar square roots; no reciprocal approximation.
    for(unsigned i=0;i<4;++i)out[i]=std::sqrt(s[i]);
}
__attribute__((noinline)) void sphere4(float cp,float sp,const float* ct,const float* st,const float* theta,float u0,float du,float v,float* out){
    float x[4],z[4],u[4];
    vst1q_f32(x,vmulq_n_f32(vld1q_f32(ct),cp));
    vst1q_f32(z,vmulq_n_f32(vld1q_f32(st),cp));
    vst1q_f32(u,vsubq_f32(vdupq_n_f32(u0),vmulq_n_f32(vld1q_f32(theta),du)));
    for(unsigned i=0;i<4;++i){out[5*i]=x[i];out[5*i+1]=sp;out[5*i+2]=z[i];out[5*i+3]=u[i];out[5*i+4]=v;}
}
bool neonDistances(){return useDistance;}
bool neonMesh(){return useMesh;}
void initNeon(bool forceScalar){
    // Deterministic vectors, including exact zero and mixed signs. No global fast-math.
    bool dOK=true,mOK=true;
    float x[4],y[4],z[4],a[20],b[20];
    for(unsigned k=0;k<256;++k){
        for(unsigned i=0;i<4;++i){
            x[i]=float(int(k*7+i*11)%101-50)*0.125f;
            y[i]=float(int(k*3+i*13)%127-63)*0.25f;
            z[i]=float(int(k*5+i*17)%113-56)*0.0625f;
        }
        if(k==0)x[0]=y[0]=z[0]=0;
        distanceScalar(0,0,0,x,y,z,a);distance4(0,0,0,x,y,z,b);
        for(unsigned i=0;i<4;++i)if(a[i]!=b[i])dOK=false;
        meshScalar(0.875f,-0.25f,x,y,z,1.0f,0.125f,0.75f,a);
        sphere4(0.875f,-0.25f,x,y,z,1.0f,0.125f,0.75f,b);
        for(unsigned i=0;i<20;++i)if(a[i]!=b[i])mOK=false;
    }
    log(dOK&&mOK?"NEON validation PASS":"NEON validation FAIL; affected kernel scalar");
    // Alternate execution order over several trials; use minima to reduce scheduler noise.
    uint64_t ds=~uint64_t(0),dn=ds,ms=ds,mn=ds;
    for(unsigned pass=0;pass<4;++pass){
        for(unsigned mode=0;mode<4;++mode){
            unsigned k=(mode+pass)%4;uint64_t begin=sceKernelGetProcessTimeWide();
            for(unsigned i=0;i<8192;++i){
                float o=float(i&255)*0.03125f;
                switch(k){
                    case 0:distanceScalar(o,0,0,x,y,z,a);break;
                    case 1:distance4(o,0,0,x,y,z,a);break;
                    case 2:meshScalar(o,-0.25f,x,y,z,1.0f,0.125f,0.75f,a);break;
                    default:sphere4(o,-0.25f,x,y,z,1.0f,0.125f,0.75f,a);break;
                }
                sink=a[i&3];
            }
            uint64_t elapsed=sceKernelGetProcessTimeWide()-begin;
            uint64_t* best=k==0?&ds:k==1?&dn:k==2?&ms:&mn;
            if(elapsed<*best)*best=elapsed;
        }
    }
    // Require margin to pay for gather/scatter in the actual caller.
    useDistance=!forceScalar&&dOK&&dn>0&&double(dn)*1.10<double(ds);
    useMesh=!forceScalar&&mOK&&mn>0&&double(mn)*1.10<double(ms);
    char msg[256];std::snprintf(msg,sizeof(msg),"NEON bench groups=8192 dist_scalar_us=%llu dist_neon_us=%llu mesh_scalar_us=%llu mesh_neon_us=%llu dist_active=%d mesh_active=%d scalar_lab=%d",(unsigned long long)ds,(unsigned long long)dn,(unsigned long long)ms,(unsigned long long)mn,int(useDistance),int(useMesh),int(forceScalar));log(msg);
}
void meshCacheStats(bool hit,std::size_t bytes){
    static unsigned calls=0,hits=0,misses=0;static uint64_t copied=0;
    ++calls;if(hit){++hits;copied+=bytes;}else ++misses;
    if(calls%240==0){char msg[128];std::snprintf(msg,sizeof(msg),"MESHCACHE calls=%u hits=%u misses=%u reused_bytes=%llu",calls,hits,misses,(unsigned long long)copied);log(msg);hits=misses=0;copied=0;}
}
}
