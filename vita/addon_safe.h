// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string>
#include <algorithm>
#include <cctype>
namespace vita {
inline bool addonIdValid(const std::string& s) {
    if(s.size()!=36)return false;
    for(unsigned i=0;i<36;++i)if(i==8||i==13||i==18||i==23){if(s[i]!='-')return false;}else if(!std::isxdigit(static_cast<unsigned char>(s[i])))return false;
    return true;
}
inline std::string addonIdFrom(const std::string& s) {
    if(addonIdValid(s))return s;
    if(s.compare(0,12,"celaddon://")!=0&&s.compare(0,21,"https://celestia.mobi/")!=0)return {};
    for(size_t i=0;i+36<=s.size();++i)if(addonIdValid(s.substr(i,36)))return s.substr(i,36);
    return {};
}
inline bool addonPathValid(const std::string& path) {
    if(path.empty()||path.size()>220||path.front()=='/'||path.find('\\')!=std::string::npos||path.find(':')!=std::string::npos)return false;
    size_t start=0;
    while(start<path.size()){
        auto end=path.find('/',start);if(end==std::string::npos)end=path.size();
        auto part=path.substr(start,end-start);
        if(part.empty()||part.front()=='.'||part.back()==' '||part.back()=='.')return false;
        for(unsigned char c:part)if(c<32||c==127)return false;
        start=end+1;
    }
    return true;
}
inline bool addonFileAllowed(std::string path) {
    auto dot=path.rfind('.');if(dot==std::string::npos)return false;
    auto ext=path.substr(dot);std::transform(ext.begin(),ext.end(),ext.begin(),[](char c){return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));});
    const char* allowed[]={".ssc",".stc",".dsc",".xyz",".xyzv",".xyzvbin",".cmod",".3ds",".png",".jpg",".jpeg",".dds",".bmp",".tga",".txt",".md",".pdf",".html",".htm",".json",".dat",".ctx",".dxt5",".scc",".sccbin",".catalog",".xml"};
    for(auto e:allowed)if(ext==e)return true;
    return false;
}
}
