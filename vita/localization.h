#pragma once
#include <cstring>
#include <cstddef>
#include "locale_generated.h"
namespace vita {
inline unsigned& localeLanguage(){static unsigned language=0;return language;}
inline void setLocaleLanguage(unsigned l){localeLanguage()=l<=5?l:0;}
template<std::size_t N> inline const char* translateTable(const char* key,const VitaMessage (&t)[N]){
    std::size_t lo=0,hi=N;
    while(lo<hi){auto m=lo+(hi-lo)/2;if(std::strcmp(t[m].key,key)<0)lo=m+1;else hi=m;}
    return lo<N&&std::strcmp(t[lo].key,key)==0?t[lo].value:key;
}
inline const char* localText(const char* key,unsigned l){
    switch(l){case 1:return translateTable(key,vitaMessages1);case 2:return translateTable(key,vitaMessages2);case 3:return translateTable(key,vitaMessages3);case 4:return translateTable(key,vitaMessages4);case 5:return translateTable(key,vitaMessages5);default:return key;}
}
}
