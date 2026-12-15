// SPDX-License-Identifier: GPL-2.0-or-later
#include "hardware_budget.h"
#include <cassert>
#include <cstdio>
int main(){
    using namespace vita;
    assert(growRequest(0)==0);
    assert(growRequest(256*MiB)==125*MiB);
    assert(growRequest(381*MiB)==0);
    assert(growRequest(400*MiB)==0);
    assert(growRequest(380*MiB+1)==0);
    assert(poolThreshold(128*MiB,VmemTarget,VmemReserve)==16*MiB);
    assert(poolThreshold(112*MiB,VmemTarget,VmemReserve)==4*MiB);
    assert(usedBytes(112,30)==82 && usedBytes(1,2)==0);
    assert(textureFits(1024,512,1,3*MiB));
    assert(!textureFits(1024,512,1,2*MiB));
    assert(!textureFits(8192,4096,1,381*MiB));
    assert(!textureFits(0,1,1,381*MiB));
    assert(!textureFits(1024,512,14,381*MiB));
    std::puts("HW_BUDGET policy PASS");
}
