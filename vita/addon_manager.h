// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>
#include <vector>
#include <atomic>
#include <cstdint>
#include "online_catalog.h"
namespace vita {
struct SmallBody {std::string id,name,designation,fullName;bool comet=false;double a=0,e=0,i=0,node=0,arg=0,mean=0,period=0,epoch=0,diameter=0;};
struct AddonEntry {std::string id,name,description,url,checksum,type;int minVersion=0;};
class AddonManager {
public:
    enum Job{Idle,Catalog,Metadata,Install,InstallFlightModel,Wiki,News,Exoplanets,Asteroids,Comets,Trajectories,UpdateCheck,UpdateDownload};
    ~AddonManager();
    bool start(Job,const std::string& id="",const std::string& language="en");
    void cancel(){cancelled.store(true);}
    bool poll();
    bool busy()const{return active!=Idle;}
    Job job()const{return active;}
    unsigned received()const{return bytes.load();}
    unsigned total()const{return expected.load();}
    const std::vector<AddonEntry>& entries()const{return catalog;}
    const AddonEntry& item()const{return selected;}
    const std::string& error()const{return failure;}
    bool ok()const{return success;}
    const std::vector<std::string>& onlineRows()const{return content;}
    const std::string& photo()const{return photoFile;}
    bool cached()const{return cacheUsed;}
    bool updateReady()const{return !releaseUrl.empty();}
    const std::vector<SmallBody>& smallBodyEntries()const{return bodies;}
    const std::vector<ExoplanetEntry>& exoplanetEntries()const{return exoplanets;}
    bool exoplanetInstalled(const ExoplanetEntry&)const;
    unsigned importExoplanets(const std::vector<std::string>& allowed);
    bool smallBodyInstalled(const std::string&)const;
    unsigned importSmallBodies(const std::vector<std::string>& allowed);
    bool installed(const std::string&)const;
    bool flightInstalled(const std::string&)const;
    static std::vector<std::string> extraDirectories();
private:
    static int worker(unsigned,void*);
    void run();
    Job active=Idle;int thread=-1;
    std::atomic<bool> done{false},cancelled{false};
    std::atomic<unsigned> bytes{0},expected{0};
    std::string requestId,lang,failure;
    std::vector<AddonEntry> catalog;
    AddonEntry selected;
    std::vector<std::string> content;
    std::vector<SmallBody> bodies;
    std::vector<ExoplanetEntry> exoplanets;
    std::string photoFile,releaseUrl,releaseDigest;
    bool cacheUsed=false;
    bool success=false;
};
}
