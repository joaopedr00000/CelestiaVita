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
namespace vita {
namespace {
const std::string root="ux0:data/CelestiaVita";
const std::string extras=root+"/extras";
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
    curl_easy_setopt(c,CURLOPT_USERAGENT,"CelestiaVita/0.29");
    curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,15L);curl_easy_setopt(c,CURLOPT_TIMEOUT,300L);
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
void extract(std::atomic<bool>& cancel){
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
            if(!addonFileAllowed(name))throw std::runtime_error("Unsupported or executable file in add-on");
            if(st.size>MaxFile||expanded+st.size>MaxExpanded)throw std::runtime_error("Add-on exceeds Vita limits");expanded+=st.size;
            auto ext=lower(name.substr(name.rfind('.')));if(ext==".ssc"||ext==".stc"||ext==".dsc")data=true;
            std::string path=stage+"/"+name;parents(path);
            zip_file_t* in=zip_fopen_index(z,i,0);if(!in)throw std::runtime_error("ZIP open failed");
            FILE* out=std::fopen(path.c_str(),"wb");if(!out){zip_fclose(in);throw std::runtime_error("Storage write failed");}
            char buf[16384];uint64_t copied=0;bool ok=true;
            while(copied<st.size){if(cancel.load()){ok=false;break;}auto got=zip_fread(in,buf,std::min<uint64_t>(sizeof(buf),st.size-copied));if(got<=0||std::fwrite(buf,1,static_cast<size_t>(got),out)!=static_cast<size_t>(got)){ok=false;break;}copied+=got;}
            if(ok&&zip_fread(in,buf,1)!=0)ok=false;
            if(std::fclose(out)!=0)ok=false;if(zip_fclose(in)!=0)ok=false;
            if(!ok||copied!=st.size)throw std::runtime_error("ZIP CRC or storage error");
        }
        if(!data)throw std::runtime_error("No Celestia catalog in ZIP");
    }catch(...){zip_discard(z);throw;}
    zip_discard(z);
}
}
AddonManager::~AddonManager(){cancel();if(thread>=0){sceKernelWaitThreadEnd(thread,nullptr,nullptr);sceKernelDeleteThread(thread);}}
std::vector<std::string> AddonManager::extraDirectories(){directory(root);directory(extras);return {extras};}
bool AddonManager::installed(const std::string& id)const{return addonIdValid(id)&&exists(extras+"/"+lower(id));}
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
        directory(root);directory(extras);Net net;if(!net.curl)throw std::runtime_error("Network initialization failed");
        Sink s;s.limit=1024*1024;s.cancel=&cancelled;s.bytes=&bytes;s.total=&expected;
        if(active==Catalog){
            get("https://celestia.mobi/resources/updated?lang="+lang,s);catalog=parseCatalog(s.body);
            if(catalog.empty())throw std::runtime_error("Catalog layout unavailable; enter add-on ID");
        }else if(active==Metadata){
            if(!addonIdValid(requestId))throw std::runtime_error("Invalid add-on ID");
            get("https://celestia.mobi/api/2/resource/item?lang="+lang+"&item="+requestId,s);selected=parseItem(s.body,requestId);
        }else if(active==Install){
            if(!addonIdValid(selected.id)||installed(selected.id)||selected.type=="hook"||selected.type=="script")throw std::runtime_error("Already installed or unsupported type");
            if(selected.minVersion>0)throw std::runtime_error("Modern Celestia API requirement; compatibility not verified");
            clearTree(stage);unlink(archive.c_str());directory(stage);
            s.limit=MaxArchive;s.file=std::fopen(archive.c_str(),"wb");if(!s.file)throw std::runtime_error("Cannot open download file");
            try{get(selected.url,s);}catch(...){std::fclose(s.file);throw;}
            if(std::fclose(s.file)!=0)throw std::runtime_error("Download write failed");
            verifyChecksum(archive,selected.checksum);extract(cancelled);
            if(cancelled.load())throw std::runtime_error("Cancelled");
            const auto destination=extras+"/"+lower(selected.id);
            if(exists(destination)||sceIoRename(stage.c_str(),destination.c_str())<0)throw std::runtime_error("Cannot commit installation");
            unlink(archive.c_str());log("ADDON install committed; restart required");
        }
        success=true;
    }catch(const std::exception& e){failure=e.what();success=false;if(active==Install){clearTree(stage);unlink(archive.c_str());}log(("ADDON "+failure).c_str());}
    catch(...){failure="Unknown add-on error";success=false;if(active==Install){clearTree(stage);unlink(archive.c_str());}}
}
}
