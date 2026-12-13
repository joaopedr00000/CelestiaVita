// SPDX-License-Identifier: GPL-2.0-or-later
#include "addon_manager.h"
#include "addon_safe.h"
#include "platform.h"
#include "thirdparty/picojson.h"
#include <curl/curl.h>
#include <zip.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <set>
#include <vector>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <cmath>
#include <ctime>
#include <limits>
#include <map>
namespace vita {
namespace {
const std::string root="ux0:data/CelestiaVita";
const std::string extras=root+"/extras";
const std::string flightModels=root+"/flight-models";
const std::string stage=root+"/addon-stage";
const std::string archive=root+"/addon-download.part";
constexpr unsigned MaxArchive=32u*1024*1024, MaxExpanded=96u*1024*1024, MaxFile=16u*1024*1024;
bool exists(const std::string& p){struct stat s{};return stat(p.c_str(),&s)==0;}
void directory(const std::string& p){if(sceIoMkdir(p.c_str(),0777)<0&&!exists(p))throw std::runtime_error("Cannot create directory");}
void clearTree(const std::string& p){
    DIR* d=opendir(p.c_str());if(!d){unlink(p.c_str());return;}
    while(auto* e=readdir(d)){std::string n=e->d_name;if(n=="."||n=="..")continue;clearTree(p+"/"+n);}closedir(d);rmdir(p.c_str());
}
void parents(const std::string& p){size_t at=stage.size()+1;while((at=p.find('/',at))!=std::string::npos){directory(p.substr(0,at));++at;}}
struct Net {
    void* mem=nullptr;bool net=false,ctl=false,curl=false;
    Net(){
        sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
        sceSysmoduleLoadModule(SCE_SYSMODULE_HTTPS);
        mem=std::malloc(1024*1024);
        if(!mem)return;
        SceNetInitParam p{};p.memory=mem;p.size=1024*1024;p.flags=0;
        if(sceNetInit(&p)<0)return;net=true;
        if(sceNetCtlInit()<0)return;ctl=true;
        curl=curl_global_init(CURL_GLOBAL_DEFAULT)==CURLE_OK;
        if(curl){const auto* version=curl_version_info(CURLVERSION_NOW);log((std::string("ADDON TLS backend: ")+(version&&version->ssl_version?version->ssl_version:"unavailable")).c_str());}
    }
    ~Net(){if(curl)curl_global_cleanup();if(ctl)sceNetCtlTerm();if(net)sceNetTerm();std::free(mem);}
};
struct Sink {
    std::string body;FILE* file=nullptr;
    unsigned limit=0,count=0;std::atomic<bool>* cancel=nullptr;std::atomic<unsigned>* bytes=nullptr,*total=nullptr;
};
size_t receive(char* p,size_t size,size_t count,void* opaque){
    auto& s=*static_cast<Sink*>(opaque);if(size&&count>SIZE_MAX/size)return 0;
    size_t n=size*count;if(s.cancel->load()||n>s.limit-s.count)return 0;
    if(s.file){if(std::fwrite(p,1,n,s.file)!=n)return 0;}else s.body.append(p,n);
    s.count+=n;s.bytes->store(s.count);return n;
}
int progress(void* opaque,curl_off_t total,curl_off_t now,curl_off_t,curl_off_t){
    auto& s=*static_cast<Sink*>(opaque);if(total>0&&total<=s.limit)s.total->store(static_cast<unsigned>(total));
    if(total>s.limit||now>s.limit||s.cancel->load())return 1;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);return 0;
}
void get(const std::string& url,Sink& s){
    if(url.compare(0,8,"https://")!=0)throw std::runtime_error("HTTPS required");
    CURL* c=curl_easy_init();if(!c)throw std::runtime_error("HTTP init failed");
    curl_easy_setopt(c,CURLOPT_URL,url.c_str());
    curl_easy_setopt(c,CURLOPT_PROTOCOLS,static_cast<long>(CURLPROTO_HTTPS));
    curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS,static_cast<long>(CURLPROTO_HTTPS));
    curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,1L);curl_easy_setopt(c,CURLOPT_MAXREDIRS,4L);
    // Negotiate TLS 1.3 when offered; allow TLS 1.2 only for compatible servers.
    if(curl_easy_setopt(c,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2|CURL_SSLVERSION_MAX_TLSv1_3))!=CURLE_OK){curl_easy_cleanup(c);throw std::runtime_error("TLS configuration failed");}
    curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);
    curl_easy_setopt(c,CURLOPT_CAINFO,"app0:loading/cacert.pem");
    curl_easy_setopt(c,CURLOPT_USERAGENT,"CelestiaVita/0.29 (https://github.com/joaopedr00000/CelestiaVita)");
    curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,15L);
    curl_easy_setopt(c,CURLOPT_ACCEPT_ENCODING,"");curl_easy_setopt(c,CURLOPT_TIMEOUT,300L);
    curl_easy_setopt(c,CURLOPT_LOW_SPEED_LIMIT,128L);curl_easy_setopt(c,CURLOPT_LOW_SPEED_TIME,25L);
    curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,receive);curl_easy_setopt(c,CURLOPT_WRITEDATA,&s);
    curl_easy_setopt(c,CURLOPT_NOPROGRESS,0L);curl_easy_setopt(c,CURLOPT_XFERINFOFUNCTION,progress);curl_easy_setopt(c,CURLOPT_XFERINFODATA,&s);
    CURLcode rc=curl_easy_perform(c);long code=0;curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&code);
    struct curl_tlssessioninfo* tls=nullptr;
    if(curl_easy_getinfo(c,CURLINFO_TLS_SSL_PTR,&tls)==CURLE_OK&&tls&&tls->backend==CURLSSLBACKEND_OPENSSL&&tls->internals){const char* protocol=SSL_get_version(static_cast<SSL*>(tls->internals));if(protocol)log((std::string("ADDON TLS negotiated: ")+protocol).c_str());}
    curl_easy_cleanup(c);
    if(rc!=CURLE_OK||code<200||code>=300||s.count==0)throw std::runtime_error(s.cancel->load()?"Cancelled":std::string("HTTP error ")+std::to_string(code)+" / "+curl_easy_strerror(rc));
}
std::string field(const picojson::object& o,const char* key){
    auto i=o.find(key);return i!=o.end()&&i->second.is<std::string>()?i->second.get<std::string>():std::string();
}
std::string lower(std::string s){std::transform(s.begin(),s.end(),s.begin(),[](char c){return char(std::tolower(static_cast<unsigned char>(c)));});return s;}
std::string plain(std::string s){
    std::string out;bool tag=false;for(char c:s){if(c=='<'){tag=true;continue;}if(c=='>'){tag=false;continue;}if(!tag){if(c=='\r'||c=='\n'||c=='\t')c=' ';if(c==' '&&(out.empty()||out.back()==' '))continue;out+=c;}}
    for(const auto& pair:std::vector<std::pair<std::string,std::string>>{{"&amp;","&"},{"&quot;","\""},{"&#39;","'"},{"&nbsp;"," "}}){size_t i=0;while((i=out.find(pair.first,i))!=std::string::npos){out.replace(i,pair.first.size(),pair.second);i+=pair.second.size();}}
    while(!out.empty()&&out.back()==' ')out.pop_back();return out.substr(0,180);
}
std::vector<AddonEntry> parseCatalog(const std::string& html){
    std::vector<AddonEntry> list;std::set<std::string> seen;size_t at=0;
    while((at=html.find("href=",at))!=std::string::npos&&list.size()<80){
        at+=5;if(at>=html.size()||(html[at]!='\''&&html[at]!='\"'))continue;
        char q=html[at++];auto end=html.find(q,at);if(end==std::string::npos)break;
        std::string link=html.substr(at,end-at);at=end+1;
        if(link.compare(0,10,"resources/")==0||link.compare(0,6,"addon?")==0)link="/"+link;
        if(link.find("/resources/item")==std::string::npos&&link.find("/addon?")==std::string::npos)continue;
        auto id=addonIdFrom(link.compare(0,8,"https://")==0?link:"https://celestia.mobi"+link);if(id.empty())continue;
        auto key=lower(id);if(!seen.insert(key).second)continue;
        auto start=html.find('>',at);auto close=html.find("</a>",at);std::string name;
        if(start!=std::string::npos&&close!=std::string::npos&&close>start&&close-start<4096)name=plain(html.substr(start+1,close-start-1));
        if(name.empty())name=id;
        AddonEntry e;e.id=id;e.name=name;list.push_back(e);
    }
    return list;
}
AddonEntry parseItem(const std::string& body,const std::string& id){
    picojson::value v;std::string error=picojson::parse(v,body);if(!error.empty()||!v.is<picojson::object>())throw std::runtime_error("Invalid catalog response");
    auto obj=v.get<picojson::object>();
    for(auto key:{"data","result"}){auto it=obj.find(key);if(it!=obj.end()&&it->second.is<picojson::object>()){auto nested=it->second.get<picojson::object>();obj=std::move(nested);break;}}
    AddonEntry e;e.id=field(obj,"id");e.name=field(obj,"name");e.description=plain(field(obj,"description"));e.url=field(obj,"item");e.checksum=field(obj,"checksum");e.type=field(obj,"type");
    auto it=obj.find("minVersion");if(it!=obj.end()&&it->second.is<double>())e.minVersion=static_cast<int>(it->second.get<double>());
    if(lower(e.id)!=lower(id)||e.name.empty()||e.url.compare(0,8,"https://")!=0)throw std::runtime_error("Missing download metadata");
    return e;
}
void verifyChecksum(const std::string& path,std::string hash){
    if(hash.empty())return;
    hash=lower(hash);const EVP_MD* md=nullptr;
    if(hash.size()==64)md=EVP_sha256();else if(hash.size()==40)md=EVP_sha1();else if(hash.size()==32)md=EVP_md5();else throw std::runtime_error("Unsupported checksum");
    for(char c:hash)if(!std::isxdigit(static_cast<unsigned char>(c)))throw std::runtime_error("Invalid checksum");
    FILE* in=std::fopen(path.c_str(),"rb");if(!in)throw std::runtime_error("Cannot read download");
    EVP_MD_CTX* ctx=EVP_MD_CTX_new();if(!ctx){std::fclose(in);throw std::runtime_error("Digest allocation failed");}
    bool ok=EVP_DigestInit_ex(ctx,md,nullptr)==1;unsigned char buf[8192];size_t n;
    while(ok&&(n=std::fread(buf,1,sizeof(buf),in))>0)ok=EVP_DigestUpdate(ctx,buf,n)==1;
    if(std::ferror(in))ok=false;std::fclose(in);unsigned char out[EVP_MAX_MD_SIZE];unsigned len=0;
    if(ok)ok=EVP_DigestFinal_ex(ctx,out,&len)==1;EVP_MD_CTX_free(ctx);
    std::string actual;const char* hex="0123456789abcdef";for(unsigned i=0;i<len;++i){actual+=hex[out[i]>>4];actual+=hex[out[i]&15];}
    if(!ok||actual!=hash)throw std::runtime_error("Checksum mismatch");
}
void extract(std::atomic<bool>& cancel,bool modelOnly=false){
    int err=0;zip_t* z=zip_open(archive.c_str(),ZIP_RDONLY,&err);if(!z)throw std::runtime_error("Invalid ZIP");
    try{
        auto count=zip_get_num_entries(z,0);if(count<=0||count>4096)throw std::runtime_error("Too many ZIP entries");
        uint64_t expanded=0;bool data=false;std::set<std::string> names;
        for(zip_int64_t i=0;i<count;++i){
            if(cancel.load())throw std::runtime_error("Cancelled");
            zip_stat_t st;zip_stat_init(&st);if(zip_stat_index(z,i,0,&st)<0||!st.name)throw std::runtime_error("Invalid ZIP entry");
            std::string name=st.name;bool dir=!name.empty()&&name.back()=='/';if(dir)name.pop_back();
            if(name=="__MACOSX"||name.compare(0,9,"__MACOSX/")==0)continue;
            if(!addonPathValid(name)||!names.insert(lower(name)).second)throw std::runtime_error("Unsafe ZIP path");
            zip_uint8_t os=0;zip_uint32_t attr=0;if(zip_file_get_external_attributes(z,i,0,&os,&attr)<0)throw std::runtime_error("Invalid ZIP attributes");
            unsigned mode=(attr>>16)&0170000;if(os==ZIP_OPSYS_UNIX&&mode!=0&&mode!=0100000&&mode!=0040000)throw std::runtime_error("Unsupported ZIP entry type");
            if(dir){parents(stage+"/"+name);directory(stage+"/"+name);continue;}
            if(modelOnly&&!flightModelFileAllowed(name))continue;
            if(!modelOnly&&!addonFileAllowed(name))throw std::runtime_error("Unsupported or executable file in add-on");
            if(st.size>MaxFile||expanded+st.size>MaxExpanded)throw std::runtime_error("Add-on exceeds Vita limits");expanded+=st.size;
            auto dot=name.rfind('.');auto ext=dot==std::string::npos?std::string():lower(name.substr(dot));
            if(modelOnly?(ext==".cmod"||ext==".3ds"):(ext==".ssc"||ext==".stc"||ext==".dsc"))data=true;
            std::string path=stage+"/"+name;parents(path);
            zip_file_t* in=zip_fopen_index(z,i,0);if(!in)throw std::runtime_error("ZIP open failed");
            FILE* out=std::fopen(path.c_str(),"wb");if(!out){zip_fclose(in);throw std::runtime_error("Storage write failed");}
            char buf[16384];uint64_t copied=0;bool ok=true;
            while(copied<st.size){if(cancel.load()){ok=false;break;}auto got=zip_fread(in,buf,std::min<uint64_t>(sizeof(buf),st.size-copied));if(got<=0||std::fwrite(buf,1,static_cast<size_t>(got),out)!=static_cast<size_t>(got)){ok=false;break;}copied+=got;}
            if(ok&&zip_fread(in,buf,1)!=0)ok=false;
            if(std::fclose(out)!=0)ok=false;if(zip_fclose(in)!=0)ok=false;
            if(!ok||copied!=st.size)throw std::runtime_error("ZIP CRC or storage error");
        }
        if(!data)throw std::runtime_error(modelOnly?"No compatible CMOD/3DS model in ZIP":"No Celestia catalog in ZIP");
    }catch(...){zip_discard(z);throw;}
    zip_discard(z);
}
const std::string onlineCache=root+"/online-cache";
std::string encode(const std::string& x){
    std::string y;const char* hex="0123456789ABCDEF";
    for(unsigned char c:x){if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')y+=char(c);else{y+='%';y+=hex[c>>4];y+=hex[c&15];}}return y;
}
std::string cacheKey(const std::string& s){
    unsigned char hash[EVP_MAX_MD_SIZE];unsigned n=0;
    if(EVP_Digest(s.data(),s.size(),hash,&n,EVP_sha256(),nullptr)!=1)throw std::runtime_error("Cache digest failed");
    std::string key;const char* hex="0123456789abcdef";for(unsigned i=0;i<n;++i){key+=hex[hash[i]>>4];key+=hex[hash[i]&15];}return key;
}
std::string readBounded(const std::string& path,size_t limit){
    std::ifstream in(path.c_str(),std::ios::binary);if(!in){in.clear();in.open((path+".old").c_str(),std::ios::binary);if(!in)return {};}
    std::string s;char b[8192];while(in){in.read(b,sizeof(b));auto n=in.gcount();if(n<0||size_t(n)>limit-s.size())return {};s.append(b,size_t(n));}return s;
}
void writeAtomic(const std::string& path,const std::string& value){
    std::string temp=path+".part";FILE* f=std::fopen(temp.c_str(),"wb");if(!f)throw std::runtime_error("Storage unavailable");
    bool ok=std::fwrite(value.data(),1,value.size(),f)==value.size();if(std::fclose(f)!=0)ok=false;
    if(!ok){unlink(temp.c_str());throw std::runtime_error("Cache write failed");}
    const std::string backup=path+".old";unlink(backup.c_str());
    const bool previous=exists(path);
    if(previous&&sceIoRename(path.c_str(),backup.c_str())<0){unlink(temp.c_str());throw std::runtime_error("Cache backup failed");}
    if(sceIoRename(temp.c_str(),path.c_str())<0){if(previous)sceIoRename(backup.c_str(),path.c_str());unlink(temp.c_str());throw std::runtime_error("Cache write failed");}
    unlink(backup.c_str());
}
std::string bodyRequest(const std::string& url,Sink base,unsigned limit){
    base.body.clear();base.file=nullptr;base.count=0;base.limit=limit;base.bytes->store(0);base.total->store(0);get(url,base);return base.body;
}
void pruneOnlineCache(const std::string& keep){
    struct Entry{std::string path;uint64_t size;time_t time;};std::vector<Entry> entries;uint64_t total=0;
    DIR* dir=opendir(onlineCache.c_str());if(!dir)return;
    while(auto* e=readdir(dir)){std::string name=e->d_name;if(name.size()<68)continue;auto ext=name.substr(64);if(ext!=".cache"&&ext!=".png"&&ext!=".jpg")continue;std::string p=onlineCache+"/"+name;struct stat st{};if(stat(p.c_str(),&st)!=0||!S_ISREG(st.st_mode))continue;entries.push_back({p,static_cast<uint64_t>(st.st_size),st.st_mtime});total+=st.st_size;}
    closedir(dir);std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){return a.time<b.time;});
    for(auto& e:entries){if(total<=24u*1024*1024)break;if(e.path!=keep&&unlink(e.path.c_str())==0)total-=e.size;}
}
std::string fetchCached(const std::string& url,Sink s,unsigned limit,bool online,bool& cached){
    directory(onlineCache);const auto file=onlineCache+"/"+cacheKey(url)+".cache";
    try{if(!online)throw std::runtime_error("Offline");auto b=bodyRequest(url,s,limit);if(s.cancel->load())throw std::runtime_error("Cancelled");writeAtomic(file,b);pruneOnlineCache(file);return b;}
    catch(...){if(s.cancel->load())throw;auto b=readBounded(file,limit);if(b.empty())throw;cached=true;return b;}
}
picojson::value json(const std::string& body){picojson::value v;auto e=picojson::parse(v,body);if(!e.empty())throw std::runtime_error("Invalid JSON");return v;}
const picojson::value& member(const picojson::value& v,const char* k){static const picojson::value none;if(!v.is<picojson::object>())return none;auto& o=v.get<picojson::object>();auto it=o.find(k);return it==o.end()?none:it->second;}
std::string stringValue(const picojson::value& v){return v.is<std::string>()?v.get<std::string>():std::string();}
std::string numberText(const picojson::value& v){if(v.is<double>()){std::ostringstream s;s<<std::setprecision(7)<<v.get<double>();return s.str();}return stringValue(v);}
double number(const picojson::value& v){if(v.is<double>())return v.get<double>();auto s=stringValue(v);if(s.empty())return std::numeric_limits<double>::quiet_NaN();char* end=nullptr;double d=std::strtod(s.c_str(),&end);return end&&*end==0?d:std::numeric_limits<double>::quiet_NaN();}
void wrap(std::vector<std::string>& rows,const std::string& s,size_t width=58){
    std::istringstream stream(s);std::string word,line;
    while(stream>>word&&rows.size()<180){if(!line.empty()&&line.size()+word.size()+1>width){rows.push_back(line);line.clear();}if(!line.empty())line+=' ';line+=word;}
    if(!line.empty()&&rows.size()<180)rows.push_back(line);
}
std::string xmlTag(const std::string& item,const std::string& tag){
    auto a=item.find("<"+tag);if(a==std::string::npos)return {};a=item.find('>',a);auto b=item.find("</"+tag+">",a);if(a==std::string::npos||b==std::string::npos)return {};
    std::string result=item.substr(a+1,b-a-1);if(result.compare(0,9,"<![CDATA[")==0&&result.size()>=12)result=result.substr(9,result.size()-12);return result;
}
// Refuse image dimensions above the thumbnail budget before invoking legacy decoders.
bool smallImage(const std::string& b,bool& png){
    auto u=[&](size_t i){return static_cast<unsigned char>(b[i]);};
    png=b.size()>24&&b.compare(0,8,"\x89PNG\r\n\x1a\n")==0;
    if(png){unsigned w=(unsigned(u(16))<<24)|(unsigned(u(17))<<16)|(unsigned(u(18))<<8)|u(19),h=(unsigned(u(20))<<24)|(unsigned(u(21))<<16)|(unsigned(u(22))<<8)|u(23);return w&&h&&w<=512&&h<=512;}
    if(b.size()<4||u(0)!=255||u(1)!=216)return false;
    size_t i=2;while(i+4<b.size()){
        if(u(i++)!=255)return false;while(i<b.size()&&u(i)==255)++i;if(i>=b.size())return false;unsigned marker=u(i++);
        if(marker==0xda||marker==0xd9)return false;if(marker==0x01||(marker>=0xd0&&marker<=0xd7))continue;
        if(i+2>b.size())return false;unsigned len=(u(i)<<8)|u(i+1);if(len<2||i+len>b.size())return false;
        if((marker==0xc0||marker==0xc1||marker==0xc2)&&len>=8){unsigned h=(u(i+3)<<8)|u(i+4),w=(u(i+5)<<8)|u(i+6);return w&&h&&w<=512&&h<=512;}i+=len;
    }return false;
}
std::string imageFor(const picojson::value& v,Sink s,bool online,bool& cached,std::vector<std::string>& rows){
    auto url=stringValue(member(member(v,"thumbnail"),"source"));
    auto original=stringValue(member(member(v,"originalimage"),"source"));
    if(url.find("https://upload.wikimedia.org/")!=0||original.find("https://upload.wikimedia.org/wikipedia/")!=0)return {};
    auto slash=original.rfind('/');if(slash==std::string::npos)return {};
    auto filename=original.substr(slash+1);if(filename.empty()||filename.size()>300)return {};
    // Only Wikimedia Commons images with an explicit license and author.
    if(original.find("/commons/")==std::string::npos)return {};
    auto info=json(fetchCached("https://commons.wikimedia.org/w/api.php?action=query&format=json&prop=imageinfo&iiprop=extmetadata&titles=File%3A"+filename,s,256*1024,online,cached));
    const auto& pages=member(member(info,"query"),"pages");if(!pages.is<picojson::object>())return {};
    for(const auto& page:pages.get<picojson::object>()){
        const auto& ii=member(page.second,"imageinfo");if(!ii.is<picojson::array>()||ii.get<picojson::array>().empty())continue;
        const auto& ext=member(ii.get<picojson::array>()[0],"extmetadata");
        auto lic=stringValue(member(member(ext,"LicenseShortName"),"value")),artist=plain(stringValue(member(member(ext,"Artist"),"value")));
        if(lic.empty()||artist.empty())continue;
        auto b=fetchCached(url,s,512*1024,online,cached);bool png=false;if(!smallImage(b,png))return {};
        auto path=onlineCache+"/"+cacheKey(url)+(png?".png":".jpg");writeAtomic(path,b);pruneOnlineCache(path);
        wrap(rows,"Image: "+artist+" / "+lic);wrap(rows,"Commons: "+filename);return path;
    }return {};
}
std::vector<std::string> splitComma(const std::string& line){std::vector<std::string> v;std::string x;std::istringstream s(line);while(std::getline(s,x,','))v.push_back(x);return v;}
bool real(const std::string& s,double& d){char* end=nullptr;d=std::strtod(s.c_str(),&end);if(!end||end==s.c_str())return false;while(*end&&std::isspace(static_cast<unsigned char>(*end)))++end;return !*end&&std::isfinite(d);}
void horizonRows(const std::string& raw,std::map<double,std::string>& out){
    auto start=raw.find("$SOE"),stop=raw.find("$EOE");if(start==std::string::npos||stop==std::string::npos||stop<=start||raw.find("KM-S")==std::string::npos||raw.find("Ecliptic of J2000")==std::string::npos)throw std::runtime_error("Invalid JPL frame or units");
    std::istringstream in(raw.substr(start+5,stop-start-5));std::string line;
    while(std::getline(in,line)){if(line.find_first_not_of(" \t\r")==std::string::npos)continue;auto v=splitComma(line);if(v.size()<8)throw std::runtime_error("Invalid JPL vector");
        double jd=0;if(!real(v[0],jd)||jd<2400000||jd>2600000)throw std::runtime_error("Invalid JPL epoch");
        std::ostringstream row;row<<std::setprecision(16)<<jd;for(unsigned i=2;i<8;++i){double d=0;if(!real(v[i],d)||std::abs(d)>1e14)throw std::runtime_error("Invalid JPL vector");row<<' '<<d;}out[jd]=row.str();
    }if(out.size()>16000)throw std::runtime_error("JPL sample limit");
}
std::string horizonUrl(int code,const std::string& from,const std::string& to,const std::string& step){
    return "https://ssd.jpl.nasa.gov/api/horizons.api?format=text&COMMAND="+encode("'"+std::to_string(code)+"'")+"&OBJ_DATA=%27NO%27&MAKE_EPHEM=%27YES%27&EPHEM_TYPE=%27VECTORS%27&CENTER=%27500%4010%27&REF_PLANE=%27ECLIPTIC%27&REF_SYSTEM=%27ICRF%27&VEC_CORR=%27NONE%27&OUT_UNITS=%27KM-S%27&CSV_FORMAT=%27YES%27&VEC_TABLE=%272%27&START_TIME="+encode("'"+from+"'")+"&STOP_TIME="+encode("'"+to+"'")+"&STEP_SIZE="+encode("'"+step+"'");
}
// The source remains the original bundled trajectory until both missions validate.
void updateVoyager(Sink s,bool online,bool& cached,std::vector<std::string>& rows){
    if(!online)throw std::runtime_error("Network required for ephemeris refresh");
    const std::string st=root+"/jpl-stage",dest=root+"/jpl-ephemeris";
    clearTree(st);directory(st);directory(st+"/data");
    std::ostringstream ssc;
    try{
        for(unsigned i=1;i<=2;++i){std::map<double,std::string> samples;int code=i==1?-31:-32;
            horizonRows(bodyRequest(horizonUrl(code,i==1?"1977-09-06":"1977-08-21","1990-01-01","1 d"),s,2*1024*1024),samples);
            horizonRows(bodyRequest(horizonUrl(code,"1990-01-01","2030-01-01","10 d"),s,1024*1024),samples);
            if(samples.size()<5500||samples.begin()->first>2444000||samples.rbegin()->first<2462400)throw std::runtime_error("Incomplete JPL coverage");
            std::ostringstream data;for(const auto& e:samples)data<<e.second<<'\n';
            std::string file="voyager"+std::to_string(i)+"-online.xyzv";writeAtomic(st+"/data/"+file,data.str());
            ssc<<std::setprecision(12)<<"Modify \"Voyager "<<i<<"\" \"Sol\"\n{\n Beginning "<<samples.begin()->first<<"\n Ending "<<samples.rbegin()->first<<"\n OrbitFrame { EclipticJ2000 { Center \"Sol\" } }\n SampledTrajectory { Source \""<<file<<"\" DoublePrecision true Interpolation \"cubic\" }\n}\n";
            rows.push_back("Voyager "+std::to_string(i)+": "+std::to_string(samples.size())+" JPL samples");
        }
        writeAtomic(st+"/voyager-update.ssc",ssc.str());
        const std::string old=root+"/jpl-backup";clearTree(old);
        if(exists(dest)&&sceIoRename(dest.c_str(),old.c_str())<0)throw std::runtime_error("Cannot preserve previous ephemeris");
        if(sceIoRename(st.c_str(),dest.c_str())<0){if(exists(old))sceIoRename(old.c_str(),dest.c_str());throw std::runtime_error("Cannot activate ephemeris");}
        clearTree(old);rows.push_back("NASA/JPL Horizons: restart to load (predictions to 2030)");
    }catch(...){clearTree(st);throw;}
}
// Small-body datasets are stored separately; no arbitrary upstream SSC is executed.
bool safeBodyName(const std::string& x){
    if(x.empty()||x.size()>64)return false;
    for(unsigned char c:x)if(!std::isalnum(c)&&c!=' '&&c!='-'&&c!='.'&&c!='+'&&c!='\''&&c!='('&&c!=')')return false;
    return true;
}
bool safeBodyId(const std::string& x){return !x.empty()&&x.size()<=16&&std::all_of(x.begin(),x.end(),[](char c){return c>='0'&&c<='9';});}
bool newerRelease(std::string tag){
    if(!tag.empty()&&(tag[0]=='v'||tag[0]=='V'))tag.erase(0,1);
    unsigned values[3]={0,0,0},n=0;size_t at=0;
    while(at<tag.size()&&n<3){size_t end=tag.find('.',at);if(end==std::string::npos)end=tag.size();if(end==at||end-at>5)return false;unsigned value=0;for(size_t i=at;i<end;++i){if(tag[i]<'0'||tag[i]>'9')return false;value=value*10+unsigned(tag[i]-'0');}values[n++]=value;if(end==tag.size()){at=end;break;}at=end+1;if(at==tag.size())return false;}
    if(at!=tag.size()||n<2)return false;
    return values[0]>0||values[1]>29||(values[1]==29&&values[2]>0);
}
void readSmallBodies(const picojson::value& v,std::vector<std::string>& rows,std::vector<SmallBody>& bodies,bool comet){
    const auto& list=member(v,"data"),fields=member(v,"fields");
    if(!list.is<picojson::array>()||!fields.is<picojson::array>())throw std::runtime_error("Invalid SBDB response");
    const char* expected[]={"spkid","name","pdes","full_name","a","e","i","om","w","ma","per_y","epoch","diameter","equinox"};
    const auto& keys=fields.get<picojson::array>();if(keys.size()!=14)throw std::runtime_error("Unexpected SBDB columns");
    for(unsigned i=0;i<14;++i)if(stringValue(keys[i])!=expected[i])throw std::runtime_error("Unexpected SBDB columns");
    std::set<std::string> seen;
    for(const auto& entry:list.get<picojson::array>()){
        if(!entry.is<picojson::array>())continue;const auto& v=entry.get<picojson::array>();if(v.size()!=14)continue;
        SmallBody b;b.id=stringValue(v[0]);b.name=stringValue(v[1]);b.designation=stringValue(v[2]);b.fullName=stringValue(v[3]);b.comet=comet;
        if(b.name.empty())b.name=b.designation;
        b.a=number(v[4]);b.e=number(v[5]);b.i=number(v[6]);b.node=number(v[7]);b.arg=number(v[8]);b.mean=number(v[9]);b.period=number(v[10]);b.epoch=number(v[11]);b.diameter=number(v[12]);
        rows.push_back(plain(b.fullName));wrap(rows,"a="+numberText(v[4])+" AU  e="+numberText(v[5])+"  i="+numberText(v[6])+" deg  diameter="+numberText(v[12])+" km");
        // Only complete elliptic J2000 elements with measured diameter are eligible.
        const double values[]={b.a,b.e,b.i,b.node,b.arg,b.mean,b.period,b.epoch,b.diameter};
        bool finite=true;for(double x:values)if(!std::isfinite(x))finite=false;
        if(finite&&safeBodyId(b.id)&&safeBodyName(b.name)&&stringValue(v[13])=="J2000"&&b.a>0&&b.a<10000&&b.e>=0&&b.e<1&&b.i>=0&&b.i<=180&&std::abs(b.node)<=360&&std::abs(b.arg)<=360&&std::abs(b.mean)<=360&&b.period>0&&b.period<1000000&&b.epoch>2400000&&b.epoch<2600000&&b.diameter>0&&b.diameter<3000&&seen.insert(b.id).second)bodies.push_back(b);
        if(rows.size()>150)break;
    }
    if(rows.empty())throw std::runtime_error("Empty SBDB result");
    rows.push_back("NASA/JPL SBDB: "+std::to_string(bodies.size())+" compatible orbits; osculating approximation");
}

}
AddonManager::~AddonManager(){cancel();if(thread>=0){sceKernelWaitThreadEnd(thread,nullptr,nullptr);sceKernelDeleteThread(thread);}}
std::vector<std::string> AddonManager::extraDirectories(){directory(root);directory(extras);std::vector<std::string> dirs{extras};if(exists(root+"/jpl-small-bodies"))dirs.push_back(root+"/jpl-small-bodies");if(exists(root+"/online-exoplanets"))dirs.push_back(root+"/online-exoplanets");if(exists(root+"/jpl-ephemeris/voyager-update.ssc"))dirs.push_back(root+"/jpl-ephemeris");else if(exists(root+"/jpl-backup/voyager-update.ssc"))dirs.push_back(root+"/jpl-backup");return dirs;}
bool AddonManager::exoplanetInstalled(const ExoplanetEntry& e)const{return exists(root+"/online-exoplanets/"+cacheKey(e.host+"/"+e.name)+".ssc");}
unsigned AddonManager::importExoplanets(const std::vector<std::string>& allowed){
    if(busy())return 0;auto dir=root+"/online-exoplanets";directory(dir);
    unsigned files=0;DIR* d=opendir(dir.c_str());if(d){while(auto* e=readdir(d)){std::string n=e->d_name;if(n.size()>4&&n.substr(n.size()-4)==".ssc")++files;}closedir(d);}
    unsigned count=0;for(const auto& e:exoplanets){auto name=e.host+"/"+e.name;if(std::find(allowed.begin(),allowed.end(),name)==allowed.end())continue;auto content=exoplanetSSC(e);if(content.empty())continue;bool installed=exoplanetInstalled(e);if(!installed&&files>=128)continue;writeAtomic(dir+"/"+cacheKey(name)+".ssc",content);if(!installed)++files;++count;}return count;
}
bool AddonManager::smallBodyInstalled(const std::string& id)const{return safeBodyId(id)&&exists(root+"/jpl-small-bodies/"+id+".ssc");}
unsigned AddonManager::importSmallBodies(const std::vector<std::string>& allowed){
    if(busy())return 0;
    const auto folder=root+"/jpl-small-bodies";directory(folder);
    unsigned files=0;DIR* dir=opendir(folder.c_str());if(dir){while(auto* e=readdir(dir)){std::string n=e->d_name;if(n.size()>4&&n.substr(n.size()-4)==".ssc")++files;}closedir(dir);}
    unsigned count=0;std::set<std::string> names;
    for(const auto& b:bodies){if(std::find(allowed.begin(),allowed.end(),b.id)==allowed.end()||!names.insert(lower(b.name)).second)continue;
        const bool existing=smallBodyInstalled(b.id);if(!existing&&files>=256)continue;
        std::ostringstream s;s<<std::setprecision(16)<<"# NASA/JPL SBDB, osculating J2000 elements, spherical visual approximation\n\""<<b.name<<"\" \"Sol\"\n{\n Class \""<<(b.comet?"comet":"asteroid")<<"\"\n Radius "<<b.diameter/2<<"\n EllipticalOrbit {\n SemiMajorAxis "<<b.a<<"\n Eccentricity "<<b.e<<"\n Inclination "<<b.i<<"\n AscendingNode "<<b.node<<"\n ArgOfPericenter "<<b.arg<<"\n MeanAnomaly "<<b.mean<<"\n Period "<<b.period<<"\n Epoch "<<b.epoch<<"\n }\n InfoURL \"https://ssd.jpl.nasa.gov/tools/sbdb_lookup.html#/?sstr="<<b.id<<"\"\n}\n";
        writeAtomic(folder+"/"+b.id+".ssc",s.str());if(!existing)++files;++count;
    }return count;
}
bool AddonManager::installed(const std::string& id)const{return addonIdValid(id)&&exists(extras+"/"+lower(id));}
bool AddonManager::flightInstalled(const std::string& id)const{return addonIdValid(id)&&(exists(flightModels+"/"+lower(id))||installed(id));}
bool AddonManager::start(Job job,const std::string& id,const std::string& language){
    if(active!=Idle)return false;requestId=id;lang=language;failure.clear();success=false;done.store(false);cancelled.store(false);bytes.store(0);expected.store(0);
    active=job;thread=sceKernelCreateThread("CelestiaAddon",worker,0x10000120,256*1024,0,0,nullptr);
    if(thread<0){active=Idle;failure="Worker unavailable";return false;}
    AddonManager* self=this;if(sceKernelStartThread(thread,sizeof(self),&self)<0){sceKernelDeleteThread(thread);thread=-1;active=Idle;failure="Worker start failed";return false;}return true;
}
int AddonManager::worker(unsigned,void* arg){auto* self=*static_cast<AddonManager**>(arg);self->run();self->done.store(true,std::memory_order_release);return 0;}
bool AddonManager::poll(){if(active==Idle||!done.load(std::memory_order_acquire))return false;sceKernelWaitThreadEnd(thread,nullptr,nullptr);sceKernelDeleteThread(thread);thread=-1;active=Idle;return true;}
void AddonManager::run(){
    try{
        directory(root);directory(extras);Net net;bool online=net.curl;cacheUsed=false;
        if(active==Install||active==InstallFlightModel||active==UpdateDownload||active==Trajectories){if(!online)throw std::runtime_error("Network initialization failed");}
        Sink s;s.limit=1024*1024;s.cancel=&cancelled;s.bytes=&bytes;s.total=&expected;
        if(active==Catalog){
            catalog=parseCatalog(fetchCached("https://celestia.mobi/resources/updated?lang="+lang,s,1024*1024,online,cacheUsed));
            if(catalog.empty())throw std::runtime_error("Catalog layout unavailable; enter add-on ID");
        }else if(active==Metadata){
            if(!addonIdValid(requestId))throw std::runtime_error("Invalid add-on ID");
            selected=parseItem(fetchCached("https://celestia.mobi/api/2/resource/item?lang="+lang+"&item="+requestId,s,256*1024,online,cacheUsed),requestId);
        }else if(active==Wiki||active==News||active==Exoplanets||active==Asteroids||active==Comets||active==Trajectories||active==UpdateCheck||active==UpdateDownload){
            content.clear();photoFile.clear();bodies.clear();exoplanets.clear();
            if(active==Wiki){
                std::string wikiLang=lang=="pt_BR"?"pt":lang;auto name=requestId;
                if(wikiLang=="pt"){static const std::map<std::string,std::string> names={{"Earth","Terra"},{"Moon","Lua"},{"Sun","Sol"},{"Mercury","Mercúrio"},{"Venus","Vênus"},{"Mars","Marte"},{"Jupiter","Júpiter"},{"Saturn","Saturno"},{"Uranus","Urano"},{"Neptune","Netuno"},{"Pluto","Plutão"}};auto it=names.find(name);if(it!=names.end())name=it->second;}
                picojson::value v;try{v=json(fetchCached("https://"+wikiLang+".wikipedia.org/api/rest_v1/page/summary/"+encode(name),s,256*1024,online,cacheUsed));}catch(...){if(cancelled.load()||wikiLang=="en")throw;v=json(fetchCached("https://en.wikipedia.org/api/rest_v1/page/summary/"+encode(requestId),s,256*1024,online,cacheUsed));}
                auto extract=stringValue(member(v,"extract"));if(extract.empty())throw std::runtime_error("Article unavailable");content.push_back(stringValue(member(v,"title")));wrap(content,extract,56);wrap(content,"Wikipedia / CC BY-SA 4.0");auto link=stringValue(member(member(member(v,"content_urls"),"desktop"),"page"));wrap(content,link);try{photoFile=imageFor(v,s,online,cacheUsed,content);}catch(...){if(cancelled.load())throw;}
            }else if(active==News){
                auto rss=fetchCached("https://science.nasa.gov/feed/",s,1024*1024,online,cacheUsed);size_t at=0;unsigned count=0;
                while((at=rss.find("<item>",at))!=std::string::npos&&count<18){auto end=rss.find("</item>",at);if(end==std::string::npos)break;auto item=rss.substr(at,end-at);at=end+7;auto title=plain(xmlTag(item,"title"));if(title.empty())continue;++count;wrap(content,title);wrap(content,plain(xmlTag(item,"pubDate")));wrap(content,plain(xmlTag(item,"description")));content.push_back("NASA Science");content.push_back(" ");}
                if(!count)throw std::runtime_error("NASA RSS layout unavailable");
            }else if(active==Exoplanets){
                auto query="select top 80 pl_name,hostname,pl_orbper,pl_rade,disc_year from pscomppars order by disc_year desc,pl_name";auto v=json(fetchCached("https://exoplanetarchive.ipac.caltech.edu/TAP/sync?query="+encode(query)+"&format=json",s,512*1024,online,cacheUsed));if(!v.is<picojson::array>())throw std::runtime_error("Invalid exoplanet response");
                std::set<std::string> names;for(const auto& item:v.get<picojson::array>()){auto name=stringValue(member(item,"pl_name"));if(name.empty())continue;names.insert(catalogFold(name));content.push_back(name+" / "+stringValue(member(item,"hostname")));wrap(content,"Period: "+numberText(member(item,"pl_orbper"))+" d; Radius: "+numberText(member(item,"pl_rade"))+" Earth radii; Discovery: "+numberText(member(item,"disc_year")));if(content.size()>150)break;}if(content.empty())throw std::runtime_error("No exoplanets received");content.push_back("NASA Exoplanet Archive");try{auto data=fetchCached("https://raw.githubusercontent.com/CelestiaProject/CelestiaContent/master/data/extrasolar.ssc",s,4u*1024*1024,online,cacheUsed);exoplanets=compatibleExoplanets(data,names);content.push_back("Celestia compatible entries: "+std::to_string(exoplanets.size()));wrap(content,"Thomas W. Tarrants / CC BY 4.0. Orbital and radius estimates follow the original catalog.");}catch(...){if(cancelled.load())throw;content.push_back("Compatible Celestia source unavailable");}
            }else if(active==Asteroids||active==Comets){
                auto kind=active==Asteroids?"a":"c";const std::string filter="{\"AND\":[\"diameter|DF\",\"e|LT|1\"]}";auto v=json(fetchCached(std::string("https://ssd-api.jpl.nasa.gov/sbdb_query.api?fields=spkid,name,pdes,full_name,a,e,i,om,w,ma,per_y,epoch,diameter,equinox&sb-kind=")+kind+"&limit=60&sort=-soln_date&full-prec=true&sb-cdata="+encode(filter),s,512*1024,online,cacheUsed));readSmallBodies(v,content,bodies,active==Comets);
            }else if(active==Trajectories){updateVoyager(s,online,cacheUsed,content);
            }else if(active==UpdateCheck){
                releaseUrl.clear();releaseDigest.clear();auto v=json(fetchCached("https://api.github.com/repos/joaopedr00000/CelestiaVita/releases/latest",s,512*1024,online,cacheUsed));auto tag=stringValue(member(v,"tag_name"));if(tag.empty())throw std::runtime_error("No public release available");content.push_back("Latest public release: "+tag);wrap(content,plain(stringValue(member(v,"name"))));if(!newerRelease(tag)){content.push_back("Current or older version; no update needed");success=true;return;}if(cacheUsed){content.push_back("Offline release metadata; reconnect to verify");success=true;return;}const auto& assets=member(v,"assets");if(assets.is<picojson::array>()){for(const auto& asset:assets.get<picojson::array>()){auto name=stringValue(member(asset,"name")),url=stringValue(member(asset,"browser_download_url")),digest=stringValue(member(asset,"digest"));if(name.size()>4&&name.substr(name.size()-4)==".vpk"&&url.find("https://github.com/joaopedr00000/CelestiaVita/releases/download/")==0&&digest.compare(0,7,"sha256:")==0&&digest.size()==71){releaseUrl=url;releaseDigest=digest.substr(7);break;}}}content.push_back(releaseUrl.empty()?"No verified VPK asset":"Verified VPK available for download");
            }else if(active==UpdateDownload){
                if(releaseUrl.empty()||releaseDigest.size()!=64)throw std::runtime_error("No verified release selected");if(exists(root+"/update.vpk")){try{verifyChecksum(root+"/update.vpk",releaseDigest);content.push_back("Verified update already saved");content.push_back("ux0:data/CelestiaVita/update.vpk");success=true;return;}catch(...){}}s.limit=300u*1024*1024;std::string temp=root+"/update.vpk.part";unlink(temp.c_str());s.file=std::fopen(temp.c_str(),"wb");if(!s.file)throw std::runtime_error("Cannot write update");try{get(releaseUrl,s);}catch(...){std::fclose(s.file);unlink(temp.c_str());throw;}if(std::fclose(s.file)!=0){unlink(temp.c_str());throw std::runtime_error("Update write failed");}try{verifyChecksum(temp,releaseDigest);if(cancelled.load())throw std::runtime_error("Cancelled");{const auto dest=root+"/update.vpk",old=root+"/update.vpk.old";unlink(old.c_str());bool previous=exists(dest);if(previous&&sceIoRename(dest.c_str(),old.c_str())<0)throw std::runtime_error("Cannot preserve old update");if(sceIoRename(temp.c_str(),dest.c_str())<0){if(previous)sceIoRename(old.c_str(),dest.c_str());throw std::runtime_error("Cannot save update");}unlink(old.c_str());}}catch(...){unlink(temp.c_str());throw;}content.push_back("Verified update saved:");content.push_back("ux0:data/CelestiaVita/update.vpk");content.push_back("Install with VitaShell when ready");
            }
        }else if(active==Install||active==InstallFlightModel){
            const bool modelOnly=active==InstallFlightModel;
            if(!addonIdValid(selected.id)||(modelOnly?flightInstalled(selected.id):installed(selected.id))||selected.type=="hook"||selected.type=="script")throw std::runtime_error("Already installed or unsupported type");
            if(!modelOnly&&selected.minVersion>0)throw std::runtime_error("Modern Celestia API requirement; compatibility not verified");
            if(modelOnly)directory(flightModels);
            clearTree(stage);unlink(archive.c_str());directory(stage);
            s.limit=MaxArchive;s.file=std::fopen(archive.c_str(),"wb");if(!s.file)throw std::runtime_error("Cannot open download file");
            try{get(selected.url,s);}catch(...){std::fclose(s.file);throw;}
            if(std::fclose(s.file)!=0)throw std::runtime_error("Download write failed");
            verifyChecksum(archive,selected.checksum);extract(cancelled,modelOnly);
            if(cancelled.load())throw std::runtime_error("Cancelled");
            const auto destination=(modelOnly?flightModels:extras)+"/"+lower(selected.id);
            if(exists(destination)||sceIoRename(stage.c_str(),destination.c_str())<0)throw std::runtime_error("Cannot commit installation");
            unlink(archive.c_str());log(modelOnly?"ROCKET model assets installed; no restart":"ADDON install committed; restart required");
        }
        success=true;
    }catch(const std::exception& e){failure=e.what();success=false;if(active==Install||active==InstallFlightModel){clearTree(stage);unlink(archive.c_str());}log(("ADDON "+failure).c_str());}
    catch(...){failure="Unknown add-on error";success=false;if(active==Install||active==InstallFlightModel){clearTree(stage);unlink(archive.c_str());}}
}
}
