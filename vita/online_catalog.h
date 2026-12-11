// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>
#include <vector>
#include <set>
#include <map>
#include <sstream>
#include <cmath>
#include <cstdlib>
#include <cctype>
#include <algorithm>
#include <iomanip>
namespace vita {
struct ExoplanetEntry{
    std::string name,host;
    double radius=0,period=0,a=0,e=0,i=0,node=0,arg=0,mean=0,epoch=2451545;
};
inline std::string catalogTrim(std::string s){
    auto a=s.find_first_not_of(" \t\r\n"),b=s.find_last_not_of(" \t\r\n");return a==std::string::npos?std::string():s.substr(a,b-a+1);
}
inline std::string catalogFold(std::string s){for(auto& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
inline bool catalogNameSafe(const std::string& s){
    if(s.empty()||s.size()>80)return false;
    for(unsigned char c:s)if(!std::isalnum(c)&&c!=' '&&c!='-'&&c!='.'&&c!='+'&&c!='\''&&c!='('&&c!=')')return false;return true;
}
inline bool catalogNumber(const std::string& s,double& out){char* end=nullptr;out=std::strtod(s.c_str(),&end);if(!end||end==s.c_str())return false;while(*end&&std::isspace(static_cast<unsigned char>(*end)))++end;return !*end&&std::isfinite(out);}
inline std::string catalogClean(const std::string& s,int& opens,int& closes){
    std::string out;bool quoted=false,escaped=false;opens=closes=0;
    for(char c:s){if(!quoted&&c=='#')break;if(!escaped&&c=='"')quoted=!quoted;if(!quoted){if(c=='{')++opens;else if(c=='}')++closes;}out+=c;if(quoted&&c=='\\'&&!escaped)escaped=true;else escaped=false;}return catalogTrim(out);
}
inline bool catalogHeader(const std::string& line,std::string& name,std::string& host){
    if(line.empty()||line[0]!='"')return false;auto a=line.find('"',1);if(a==std::string::npos)return false;
    auto b=line.find_first_not_of(" \t",a+1);if(b==std::string::npos||line[b]!='"')return false;auto e=line.find('"',b+1);if(e==std::string::npos)return false;
    auto tail=catalogTrim(line.substr(e+1));if(!tail.empty()&&tail!="{")return false;
    name=line.substr(1,a-1);host=line.substr(b+1,e-b-1);auto p=name.find(':');if(p!=std::string::npos)name.resize(p);
    return catalogNameSafe(name)&&catalogNameSafe(host);
}
// Interpret only the legacy subset of the official curated SSC data; never
// execute the downloaded SSC. Optional elements retain the source engine defaults.
inline std::vector<ExoplanetEntry> compatibleExoplanets(const std::string& source,const std::set<std::string>& names){
    std::vector<ExoplanetEntry> out;
    if(source.size()>4u*1024*1024||source.substr(0,8192).find("SPDX-License-Identifier: CC-BY-4.0")==std::string::npos||source.substr(0,8192).find("Thomas W. Tarrants")==std::string::npos)return out;
    std::istringstream in(source);std::string raw;int depth=0,orbitDepth=-1;
    bool wanted=false,planet=false,valid=false,orbitPending=false,hadOrbit=false;
    ExoplanetEntry body;std::map<std::string,double> orbit;
    std::set<std::string> seen;
    while(std::getline(in,raw)&&out.size()<128){
        if(raw.size()>4096){valid=false;continue;}int opens=0,closes=0;auto line=catalogClean(raw,opens,closes);if(line.empty())continue;
        if(depth==0&&line[0]!='{'){
            body=ExoplanetEntry();orbit.clear();planet=false;orbitPending=false;hadOrbit=false;orbitDepth=-1;
            wanted=catalogHeader(line,body.name,body.host)&&names.count(catalogFold(body.name));valid=wanted;
        }
        if(wanted&&depth==1){
            if(line=="Class \"planet\"")planet=true;
            if(line.compare(0,6,"Radius")==0){auto rest=catalogTrim(line.substr(6));if(!catalogNumber(rest,body.radius))valid=false;}
            if(line.compare(0,15,"EllipticalOrbit")==0){if(hadOrbit)valid=false;orbitPending=true;hadOrbit=true;}
            if(line.compare(0,10,"OrbitFrame")==0||line.compare(0,8,"Timeline")==0||line.compare(0,17,"SampledTrajectory")==0||line.compare(0,11,"CustomOrbit")==0||line.compare(0,11,"ScriptedOrbit")==0)valid=false;
        }
        if(wanted&&orbitPending&&opens){orbitDepth=depth+1;orbitPending=false;}
        if(wanted&&orbitDepth==depth&&opens==0&&closes==0){
            std::istringstream tokens(line);std::string key;tokens>>key;std::string rest;std::getline(tokens,rest);double value=0;
            const std::set<std::string> recognized={"Period","SemiMajorAxis","Eccentricity","Inclination","AscendingNode","ArgOfPericenter","LongOfPericenter","MeanAnomaly","MeanLongitude","Epoch"};
            if(!recognized.count(key)||!catalogNumber(catalogTrim(rest),value)||orbit.count(key))valid=false;else orbit[key]=value;
        }
        int next=depth+opens-closes;if(next<0){next=0;valid=false;}if(orbitDepth>next)orbitDepth=-1;
        if(depth>0&&next==0){
            if(valid&&wanted&&planet&&hadOrbit&&orbit.count("Period")&&orbit.count("SemiMajorAxis")){
                auto v=[&](const char* key,double fallback=0.0){auto it=orbit.find(key);return it==orbit.end()?fallback:it->second;};
                body.period=v("Period");body.a=v("SemiMajorAxis");body.e=v("Eccentricity");body.i=v("Inclination");body.node=v("AscendingNode");body.arg=v("ArgOfPericenter",v("LongOfPericenter")-body.node);if(!orbit.count("ArgOfPericenter")&&!orbit.count("LongOfPericenter"))body.arg=0;body.mean=v("MeanAnomaly",v("MeanLongitude")-body.arg-body.node);if(!orbit.count("MeanAnomaly")&&!orbit.count("MeanLongitude"))body.mean=0;body.epoch=v("Epoch",2451545);
                if(body.radius>0&&body.radius<1000000&&body.period>0&&body.period<1000000&&body.a>0&&body.a<100000&&body.e>=0&&body.e<1&&std::abs(body.i)<=360&&std::abs(body.node)<=3600&&std::abs(body.arg)<=3600&&std::abs(body.mean)<=3600&&body.epoch>2000000&&body.epoch<3000000&&seen.insert(catalogFold(body.host+"/"+body.name)).second)out.push_back(body);
            }wanted=false;valid=false;
        }
        depth=next;
    }return out;
}
inline std::string exoplanetSSC(const ExoplanetEntry& b){
    if(!catalogNameSafe(b.name)||!catalogNameSafe(b.host))return {};
    std::ostringstream s;s<<std::setprecision(16)<<"# SPDX-FileCopyrightText: 2019-2026 Thomas W. Tarrants\n# SPDX-License-Identifier: CC-BY-4.0\n# Adapted from https://github.com/CelestiaProject/CelestiaContent/blob/master/data/extrasolar.ssc\n# Legacy orbital subset; spherical visual approximation; source catalog includes estimated parameters.\n\""<<b.name<<"\" \""<<b.host<<"\"\n{\n Class \"planet\"\n Radius "<<b.radius<<"\n EllipticalOrbit {\n Period "<<b.period<<"\n SemiMajorAxis "<<b.a<<"\n Eccentricity "<<b.e<<"\n Inclination "<<b.i<<"\n AscendingNode "<<b.node<<"\n ArgOfPericenter "<<b.arg<<"\n MeanAnomaly "<<b.mean<<"\n Epoch "<<b.epoch<<"\n }\n}\n";
    return s.str();
}
}
