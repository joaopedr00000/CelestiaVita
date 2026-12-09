// CPU-only persistent job pool; no OpenGL on workers.
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <atomic>
#include <cstdio>
namespace vita {
void log(const char*);
namespace {
using Task=void(*)(void*,unsigned);
struct Pool {
    SceUID threads[2]={-1,-1}, wake[2]={-1,-1}, done[2]={-1,-1};
    bool attempted=false, ready=false;
    std::atomic<bool> stopping{false}, failed{false};
    std::atomic<unsigned> next{0};
    Task task=nullptr;
    void* context=nullptr;
    unsigned jobs=0;
    unsigned counts[3]={}, cpu[3]={};
    uint64_t elapsed[3]={};
    unsigned batches=0, sum[3]={};
    uint64_t sums[3]={};
} pool;
void consume(unsigned lane){
    const uint64_t start=sceKernelGetProcessTimeWide();
    pool.cpu[lane]=unsigned(sceKernelGetCpuId());
    pool.counts[lane]=0;
    try {
        // Reserve one job for each lane before dynamic work stealing.
        if(lane<pool.jobs){pool.task(pool.context,lane);++pool.counts[lane];}
        for(;;){
            unsigned i=pool.next.fetch_add(1,std::memory_order_relaxed);
            if(i>=pool.jobs)break;
            pool.task(pool.context,i);++pool.counts[lane];
        }
    }catch(...){pool.failed.store(true,std::memory_order_release);}
    pool.elapsed[lane]=sceKernelGetProcessTimeWide()-start;
}
int worker(SceSize,void* args){
    unsigned i=*static_cast<unsigned*>(args);
    for(;;){
        if(sceKernelWaitSema(pool.wake[i],1,nullptr)<0)return -1;
        if(pool.stopping.load(std::memory_order_acquire))return 0;
        consume(i+1);
        sceKernelSignalSema(pool.done[i],1);
    }
}
}
void stopStarWorkers(){
    pool.stopping.store(true,std::memory_order_release);
    for(unsigned i=0;i<2;++i){
        if(pool.threads[i]>=0){
            sceKernelSignalSema(pool.wake[i],1);
            sceKernelWaitThreadEnd(pool.threads[i],nullptr,nullptr);
            sceKernelDeleteThread(pool.threads[i]);
            pool.threads[i]=-1;
        }
        if(pool.wake[i]>=0){sceKernelDeleteSema(pool.wake[i]);pool.wake[i]=-1;}
        if(pool.done[i]>=0){sceKernelDeleteSema(pool.done[i]);pool.done[i]=-1;}
    }
    pool.ready=false;
}
bool startStarWorkers(){
    if(pool.attempted)return pool.ready;
    pool.attempted=true;
    for(unsigned i=0;i<2;++i){
        pool.wake[i]=sceKernelCreateSema("CelestiaStarWake",0,0,1,nullptr);
        pool.done[i]=sceKernelCreateSema("CelestiaStarDone",0,0,1,nullptr);
        if(pool.wake[i]<0||pool.done[i]<0){stopStarWorkers();return false;}
        const int affinity=i==0?SCE_KERNEL_CPU_MASK_USER_1:SCE_KERNEL_CPU_MASK_USER_2;
        SceUID t=sceKernelCreateThread(i==0?"CelestiaStars1":"CelestiaStars2",worker,0x10000100,256*1024,0,affinity,nullptr);
        if(t<0){stopStarWorkers();return false;}
        if(sceKernelStartThread(t,sizeof(i),&i)<0){sceKernelDeleteThread(t);stopStarWorkers();return false;}
        pool.threads[i]=t;
    }
    pool.ready=true;
    int affinity=sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(),SCE_KERNEL_CPU_MASK_USER_0);
    char msg[128];std::snprintf(msg,sizeof(msg),"CPUPOOL ready workers=2 main_affinity_result=0x%x",unsigned(affinity));log(msg);
    return true;
}
bool parallelStarJobs(Task task,void* context,unsigned jobs){
    if(!pool.ready||jobs<3)return false;
    pool.task=task;pool.context=context;pool.jobs=jobs;
    pool.failed.store(false,std::memory_order_relaxed);
    pool.next.store(3,std::memory_order_relaxed);
    sceKernelSignalSema(pool.wake[0],1);
    sceKernelSignalSema(pool.wake[1],1);
    consume(0);
    sceKernelWaitSema(pool.done[0],1,nullptr);
    sceKernelWaitSema(pool.done[1],1,nullptr);
    ++pool.batches;
    for(unsigned i=0;i<3;++i){pool.sum[i]+=pool.counts[i];pool.sums[i]+=pool.elapsed[i];}
    if(pool.batches%60==0){
        char msg[256];std::snprintf(msg,sizeof(msg),"CPUPOOL batches=%u cores=%u,%u,%u jobs=%u,%u,%u work_us=%llu,%llu,%llu",pool.batches,pool.cpu[0],pool.cpu[1],pool.cpu[2],pool.sum[0],pool.sum[1],pool.sum[2],(unsigned long long)pool.sums[0],(unsigned long long)pool.sums[1],(unsigned long long)pool.sums[2]);log(msg);
        for(unsigned i=0;i<3;++i){pool.sum[i]=0;pool.sums[i]=0;}
    }
    return !pool.failed.load(std::memory_order_acquire);
}
}
