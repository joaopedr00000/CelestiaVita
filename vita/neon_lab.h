#pragma once
#include <cstddef>
namespace vita {
void initNeon(bool forceScalar);
bool neonDistances();
bool neonMesh();
void distance4(float ox,float oy,float oz,const float* x,const float* y,const float* z,float* out);
void sphere4(float cp,float sp,const float* ct,const float* st,const float* theta,float u0,float du,float v,float* out);
void meshCacheStats(bool hit,std::size_t bytes);
}
