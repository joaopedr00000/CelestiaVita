// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>
#include <vector>
#include <algorithm>
#include <cctype>
#include <dirent.h>
#include <sys/stat.h>
namespace vita { namespace hangar {
struct Ship {const char* id;const char* hint;double metres;};
inline Ship ship(unsigned i){
    static const Ship a[]={
        {"","",110},
        {"","",70},
        {"B4371B5B-CC90-8026-4CBB-98B02A8E7219","starship",50},
        {"B6929DF5-62CA-497B-B38D-651CC175177E","lem",7},
        {"F0FF25C4-CD08-51E4-D92E-5A15201E06B9","falcon",35},
        {"F095FCD9-D9D8-4FBA-B2CE-26FDD5CB0568","wing",13},
        {"","",100},
        {"A0A7471E-F9FD-CA2E-FC07-C93C30C29C05","voyager",344},
        {"38778909-864A-0AB5-BC56-DE2C17F189DB","orion",50},
        {"F0A0688B-F771-A22E-D3A0-4D16B8D43D7C","wing",17},
        {"F051214A-6C9E-620C-F48B-E93B1D0D696F","shuttle",20},
        {"F7CAC7DB-1005-E6CD-AC82-683EB2814E71","venator",1137},
        {"B89F1A6A-ADCA-755D-9352-8B9D0924FF5F","nebulon",300},
        {"F0CCEB03-99A3-C821-8C40-85687C8825EA","corvette",150},
        {"1D93EA6F-8FC4-A477-7660-B6B343BB8E61","shuttle",37},
        {"A2437ED3-5A19-425F-B95F-BE251D9ECD97","orion",5},
        {"DF65FECB-441D-4C2D-AE47-3FC60A0108BC","dragon",6},
        {"106292B4-8C00-E26E-2AA7-24DE5DB680E3","sivb",18}
    };
    return a[std::min(i,17u)];
}
inline unsigned count(){return 18;}
inline std::string lower(std::string s){for(auto& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
struct Asset {std::string root,file;};
inline void scan(const std::string& dir,unsigned depth,unsigned& visits,std::vector<Asset>& out){
    if(depth>7||visits>=4096||out.size()>=128)return;
    DIR* d=opendir(dir.c_str());if(!d)return;
    while(auto* e=readdir(d)){
        if(++visits>4096||out.size()>=128)break;
        std::string n=e->d_name;if(n.empty()||n[0]=='.'||n.find('/')!=std::string::npos||n.find('\\')!=std::string::npos)continue;
        std::string path=dir+"/"+n;struct stat st;
        if(stat(path.c_str(),&st))continue;
        if(S_ISDIR(st.st_mode))scan(path,depth+1,visits,out);
        else if(S_ISREG(st.st_mode)&&st.st_size>0&&st.st_size<=16*1024*1024){
            std::string low=lower(n);
            if(dir.size()>7&&lower(dir.substr(dir.size()-7))=="/models"&&
              (low.size()>5&&(low.substr(low.size()-5)==".cmod"||low.substr(low.size()-4)==".3ds")))
                out.push_back({dir.substr(0,dir.size()-7),n});
        }
    }
    closedir(d);
}
inline std::vector<Asset> assets(unsigned i){
    auto s=ship(i);std::vector<Asset> v;if(!*s.id)return v;
    unsigned visits=0;scan("ux0:data/CelestiaVita/flight-models/"+lower(s.id),0,visits,v);
    if(v.empty())scan("ux0:data/CelestiaVita/extras/"+lower(s.id),0,visits,v);
    std::sort(v.begin(),v.end(),[&](const Asset& a,const Asset& b){
        auto key=[&](const Asset& x){return *s.hint&&lower(x.file).find(s.hint)!=std::string::npos?0:1;};
        return key(a)!=key(b)?key(a)<key(b):a.file<b.file;
    });return v;
}
}}
