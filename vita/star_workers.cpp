// CPU-only persistent job pool. All GL and render callbacks stay on main.
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <atomic>
#include <cstdio>
#include <stdint.h>
namespace vita {
void log(const char*);
namespace {
using Task=void(*)(void*,unsigned);
using Bounded=bool(*)(void*,unsigned);
struct Pool {
    SceUID threads[3]={-1,-1,-1}, wake[3]={-1,-1,-1}, done[3]={-1,-1,-1};
    SceUID batchDone=-1;
    bool attempted=false,ready=false;
    unsigned workers=0;
    std::atomic<bool> stopping{false},failed{false},cancelProbe{false};
    std::atomic<unsigned> next{0},gate{0};
    // Bits 0..2: offered but unclaimed. Bits 3..5: actively using batch data.
    unsigned cooldown[3]={},meshCooldown[3]={},misses[3]={},offers[3]={},skips[3]={};
    unsigned serialSmall=0,chunk=1,granularity=256,pressure=0,relaxed=0;
    std::atomic<int> probe{-1};
    Task task=nullptr;
    Bounded bounded=nullptr;
    void* context=nullptr;
    unsigned jobs=0;
    unsigned counts[4]={},cpu[4]={},sum[4]={};
    uint64_t elapsed[4]={},sums[4]={},wakeDelay[4]={},wakePeak[4]={};
    uint64_t dispatchTime=0;
    uint64_t waitSum=0,waitPeak=0,wallSum=0; unsigned windowBatches=0;
    unsigned batches=0,meshBatches=0,meshJobs[4]={};
    uint64_t meshWait=0,meshWall=0;
} pool;
void consume(unsigned lane){
    const uint64_t start=sceKernelGetProcessTimeWide();
    pool.wakeDelay[lane]=start-pool.dispatchTime;
    pool.cpu[lane]=unsigned(sceKernelGetCpuId());
    pool.counts[lane]=0;
    try {
        // Every job comes from the same queue. A delayed worker no longer owns a reserved task.
        for(;;){
            unsigned first,amount=pool.chunk;
            if(lane==3){
                // The optional system core never claims a large or recursive job.
                // CAS leaves unclaimed work in the queue for the three user cores.
                amount=1;
                first=pool.next.load(std::memory_order_relaxed);
                if(first>=pool.jobs||!pool.bounded||!pool.bounded(pool.context,first))break;
                if(!pool.next.compare_exchange_weak(first,first+1,std::memory_order_relaxed))continue;
            }else first=pool.next.fetch_add(amount,std::memory_order_relaxed);
            if(first>=pool.jobs)break;
            const unsigned end=first+amount<pool.jobs?first+amount:pool.jobs;
            for(unsigned i=first;i<end;++i){pool.task(pool.context,i);++pool.counts[lane];}
        }
    }catch(...){pool.failed.store(true,std::memory_order_release);}
    pool.elapsed[lane]=sceKernelGetProcessTimeWide()-start;
}
int worker(SceSize,void* args){
    const unsigned i=*static_cast<unsigned*>(args);
    if(i==2){
        // Probe from a runnable user core; do not assume a plugin is installed
        // merely because the file exists or affinity creation succeeds.
        const int r=sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(),SCE_KERNEL_CPU_MASK_SYSTEM);
        if(r>=0)sceKernelDelayThread(1000);
        const int cpu=sceKernelGetCpuId();
        const bool ok=r>=0&&cpu==3&&!pool.cancelProbe.load(std::memory_order_acquire);
        if(!ok)sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(),SCE_KERNEL_CPU_MASK_USER_1);
        char msg[128];std::snprintf(msg,sizeof(msg),"CPU3 probe affinity=0x%08x actual_cpu=%d permitted=%d",unsigned(r),cpu,int(ok));log(msg);
        pool.probe.store(ok?1:0,std::memory_order_release);
        sceKernelSignalSema(pool.done[i],1);
        if(!ok)return 0;
    }
    for(;;){
        if(sceKernelWaitSema(pool.wake[i],1,nullptr)<0)return -1;
        if(pool.stopping.load(std::memory_order_acquire))return 0;
        // Claim only a currently offered batch. Stale wakeups never touch
        // stack-owned context from an earlier generation.
        const unsigned pending=1u<<i,running=pending<<3;
        unsigned state=pool.gate.load(std::memory_order_acquire);
        while(state&pending){
            if(pool.gate.compare_exchange_weak(state,(state&~pending)|running,
                    std::memory_order_acq_rel,std::memory_order_acquire)){
                consume(i+1);
                pool.gate.fetch_and(~running,std::memory_order_acq_rel);
                if(pool.batchDone>=0)sceKernelSignalSema(pool.batchDone,1);
                break;
            }
        }
    }
}
void dispose(unsigned i){
    if(pool.threads[i]>=0){
        sceKernelSignalSema(pool.wake[i],1);
        SceUInt timeout=1000000;
        if(sceKernelWaitThreadEnd(pool.threads[i],nullptr,&timeout)<0){
            log("CPUPOOL worker shutdown deferred to process exit");
            return;
        }
        sceKernelDeleteThread(pool.threads[i]);pool.threads[i]=-1;
    }
    if(pool.wake[i]>=0){sceKernelDeleteSema(pool.wake[i]);pool.wake[i]=-1;}
    if(pool.done[i]>=0){sceKernelDeleteSema(pool.done[i]);pool.done[i]=-1;}
}
bool spawn(unsigned i){
    pool.wake[i]=sceKernelCreateSema("CelestiaStarWake",0,0,1,nullptr);
    pool.done[i]=sceKernelCreateSema("CelestiaStarDone",0,0,1,nullptr);
    if(pool.wake[i]<0||pool.done[i]<0)return false;
    const int affinity=i==1?SCE_KERNEL_CPU_MASK_USER_2:SCE_KERNEL_CPU_MASK_USER_1;
    SceUID t=sceKernelCreateThread(i==0?"CelestiaStars1":i==1?"CelestiaStars2":"CelestiaStars3",worker,0x10000100,256*1024,0,affinity,nullptr);
    if(t<0)return false;
    if(sceKernelStartThread(t,sizeof(i),&i)<0){sceKernelDeleteThread(t);return false;}
    pool.threads[i]=t;
    return true;
}
}
void stopStarWorkers(){
    pool.stopping.store(true,std::memory_order_release);
    for(unsigned i=0;i<3;++i)dispose(i);
    // The shared notification is used until process exit if a worker could
    // not be joined; never delete an object that worker might still signal.
    if(pool.batchDone>=0&&pool.threads[0]<0&&pool.threads[1]<0&&pool.threads[2]<0){sceKernelDeleteSema(pool.batchDone);pool.batchDone=-1;}
    pool.ready=false;
}
bool startStarWorkers(bool allowFourth){
    if(pool.attempted)return pool.ready;
    pool.attempted=true;
    pool.batchDone=sceKernelCreateSema("CelestiaBatchDone",0,0,3,nullptr);
    for(unsigned i=0;i<2;++i){
        if(!spawn(i)){stopStarWorkers();log("CPUPOOL serial fallback");return false;}
        ++pool.workers;
    }
    if(allowFourth&&spawn(2)){
        SceUInt timeout=1000000;
        const int wait=sceKernelWaitSema(pool.done[2],1,&timeout);
        if(wait>=0&&pool.probe.load(std::memory_order_acquire)==1)++pool.workers;
        else{
            pool.cancelProbe.store(true,std::memory_order_release);
            sceKernelChangeThreadCpuAffinityMask(pool.threads[2],SCE_KERNEL_CPU_MASK_USER_1);
            log("CPUPOOL CPU3 not verified; three-core mode");
        }
    }else log("CPUPOOL CPU3 probe disabled or unavailable");
    pool.ready=true;
    int affinity=sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(),SCE_KERNEL_CPU_MASK_USER_0);
    char msg[160];std::snprintf(msg,sizeof(msg),"CPUPOOL ready workers=%u CPU3=%s main_affinity_result=0x%x",pool.workers,pool.workers==3?"available":"disabled",unsigned(affinity));log(msg);
    return true;
}
unsigned starJobGranularity(){return pool.granularity;}
bool parallelStarJobs(Task task,void* context,unsigned jobs,Bounded bounded){
    if(!pool.ready||jobs<pool.workers+1)return false;
    // Small workloads avoid dispatch and synchronization altogether.
    if(jobs<8){++pool.serialSmall;return false;}
    const uint64_t batchStart=sceKernelGetProcessTimeWide();
    pool.task=task;pool.context=context;pool.jobs=jobs;pool.bounded=bounded;
    pool.failed.store(false,std::memory_order_relaxed);
    pool.next.store(0,std::memory_order_relaxed);
    pool.dispatchTime=sceKernelGetProcessTimeWide();
    unsigned offered=0;
    unsigned* cooldown=bounded?pool.cooldown:pool.meshCooldown;
    for(unsigned i=0;i<4;++i){pool.counts[i]=0;pool.elapsed[i]=0;pool.wakeDelay[i]=0;}
    pool.chunk=jobs>=256?2u:1u;
    for(unsigned i=0;i<pool.workers;++i){
        if(cooldown[i]){--cooldown[i];++pool.skips[i];continue;}
        if(i==2&&(jobs<32||!bounded)){++pool.skips[i];continue;}
        offered|=1u<<i;++pool.offers[i];
    }
    if(pool.batchDone>=0)while(sceKernelPollSema(pool.batchDone,1)>=0){}
    pool.gate.store(offered,std::memory_order_release);
    for(unsigned i=0;i<pool.workers;++i)if(offered&(1u<<i))sceKernelSignalSema(pool.wake[i],1);
    consume(0);
    const uint64_t waitStart=sceKernelGetProcessTimeWide();
    // Atomic close: cancel only unclaimed offers; running workers must finish.
    const unsigned closing=pool.gate.fetch_and(0x38u,std::memory_order_acq_rel);
    while(pool.gate.load(std::memory_order_acquire)&0x38u){
        // A completion event wakes the caller immediately; stale notifications
        // are harmless because the acquire-load of gate is authoritative.
        if(pool.batchDone>=0){SceUInt timeout=1000;sceKernelWaitSema(pool.batchDone,1,&timeout);}
        else sceKernelDelayThread(50);
    }
    for(unsigned i=0;i<pool.workers;++i){
        if(closing&(1u<<i)){++pool.misses[i];cooldown[i]=4;}
        else if((offered&(1u<<i))&&pool.wakeDelay[i+1]>(i==2?1000u:2000u))cooldown[i]=i==2?8:4;
    }
    const uint64_t batchEnd=sceKernelGetProcessTimeWide();
    const uint64_t waitUs=batchEnd-waitStart;
    pool.waitSum+=waitUs;pool.wallSum+=batchEnd-batchStart;++pool.windowBatches;
    // Hysteresis prevents a single scheduling spike changing the job layout.
    // A finer partition limits the amount of work a preempted worker owns.
    if(!bounded){++pool.meshBatches;pool.meshWait+=waitUs;pool.meshWall+=batchEnd-batchStart;for(unsigned i=0;i<4;++i)pool.meshJobs[i]+=pool.counts[i];}
    else if(waitUs>2000u&&waitUs*3u>batchEnd-batchStart){
        pool.relaxed=0;
        if(++pool.pressure>=8){if(pool.granularity>64)pool.granularity/=2;pool.pressure=0;}
    }else{
        pool.pressure=0;
        if(++pool.relaxed>=120){if(pool.granularity<256)pool.granularity*=2;pool.relaxed=0;}
    }
    if(waitUs>pool.waitPeak)pool.waitPeak=waitUs;
    ++pool.batches;
    for(unsigned i=0;i<=pool.workers;++i){pool.sum[i]+=pool.counts[i];pool.sums[i]+=pool.elapsed[i];if(pool.wakeDelay[i]>pool.wakePeak[i])pool.wakePeak[i]=pool.wakeDelay[i];}
    if(pool.batches==1||pool.batches%60==0){
        char msg[320];std::snprintf(msg,sizeof(msg),"CPUPOOL batches=%u lanes=%u cores=%u,%u,%u,%u jobs=%u,%u,%u,%u work_us=%llu,%llu,%llu,%llu",pool.batches,pool.workers+1,pool.cpu[0],pool.cpu[1],pool.cpu[2],pool.cpu[3],pool.sum[0],pool.sum[1],pool.sum[2],pool.sum[3],(unsigned long long)pool.sums[0],(unsigned long long)pool.sums[1],(unsigned long long)pool.sums[2],(unsigned long long)pool.sums[3]);log(msg);
        std::snprintf(msg,sizeof(msg),"CPUPOOL_WAIT batches=%u count=%u mesh_batches=%u wait_avg_us=%llu wait_peak_us=%llu wall_avg_us=%llu",pool.batches,pool.windowBatches,pool.meshBatches,(unsigned long long)(pool.waitSum/pool.windowBatches),(unsigned long long)pool.waitPeak,(unsigned long long)(pool.wallSum/pool.windowBatches));log(msg);
        std::snprintf(msg,sizeof(msg),"CPUPOOL_WAKE batches=%u peak_us=%llu,%llu,%llu,%llu",pool.batches,(unsigned long long)pool.wakePeak[0],(unsigned long long)pool.wakePeak[1],(unsigned long long)pool.wakePeak[2],(unsigned long long)pool.wakePeak[3]);log(msg);
        std::snprintf(msg,sizeof(msg),"CPUPOOL_ADAPT batches=%u offers=%u,%u,%u cancelled=%u,%u,%u cooldown_skips=%u,%u,%u serial_small=%u chunk=%u grain=%u cpu3_bounded=1",pool.batches,pool.offers[0],pool.offers[1],pool.offers[2],pool.misses[0],pool.misses[1],pool.misses[2],pool.skips[0],pool.skips[1],pool.skips[2],pool.serialSmall,pool.chunk,pool.granularity);log(msg);
        for(unsigned i=0;i<3;++i){pool.offers[i]=pool.misses[i]=pool.skips[i]=0;}
        const uint64_t active=pool.sums[0]+pool.sums[1]+pool.sums[2]+pool.sums[3];
        const unsigned mainShare=active?unsigned(pool.sums[0]*100u/active):0;
        std::snprintf(msg,sizeof(msg),"CPUPOOL_LOAD [CPU-bound] status=%s cause=%s main_job_wall_share_pct=%u worker_wall_us=%llu,%llu,%llu,%llu utilization=unmeasured false_sharing=unmeasured",mainShare>70?"suspected":"not_established",mainShare>70?"main_lane_dominates_job_wall_time":"job_wall_distribution",mainShare,(unsigned long long)pool.sums[0],(unsigned long long)pool.sums[1],(unsigned long long)pool.sums[2],(unsigned long long)pool.sums[3]);log(msg);
        pool.serialSmall=0;
        for(unsigned i=0;i<4;++i)pool.wakePeak[i]=0;
        if(pool.meshBatches){
            std::snprintf(msg,sizeof(msg),"CPUPOOL_MESH batches=%u jobs=%u,%u,%u,%u wait_avg_us=%llu wall_avg_us=%llu",pool.meshBatches,pool.meshJobs[0],pool.meshJobs[1],pool.meshJobs[2],pool.meshJobs[3],(unsigned long long)(pool.meshWait/pool.meshBatches),(unsigned long long)(pool.meshWall/pool.meshBatches));log(msg);
        }
        pool.waitSum=pool.waitPeak=pool.wallSum=0;pool.windowBatches=0;pool.meshBatches=0;pool.meshWait=pool.meshWall=0;
        for(unsigned i=0;i<4;++i)pool.meshJobs[i]=0;
        for(unsigned i=0;i<4;++i){pool.sum[i]=0;pool.sums[i]=0;}
    }
    return !pool.failed.load(std::memory_order_acquire);
}
}
