// SPDX-License-Identifier: GPL-2.0-or-later
#include "navigation_ui.h"
#include "addon_safe.h"
#include "clock_sync.h"
#include "localization.h"
#include <celengine/simulation.h>
#include <celengine/observer.h>
#include <celengine/selection.h>
#include <celengine/render.h>
#include <celengine/universe.h>
#include <celengine/stardb.h>
#include <celengine/dsodb.h>
#include <celengine/deepskyobj.h>
#include <celengine/solarsys.h>
#include <celengine/body.h>
#include <celengine/marker.h>
#include <celengine/rotation.h>
#include <celestia/url.h>
#include <celestia/eclipsefinder.h>
#include <psp2/appmgr.h>
#include <dirent.h>
#include <functional>
#include <cctype>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <psp2/ime_dialog.h>
#include <psp2/common_dialog.h>
#include <celengine/starname.h>
namespace vita {
namespace {
const char* prefPath="ux0:data/CelestiaVita/navigation.cfg";
const char* favPath="ux0:data/CelestiaVita/favorites.txt";
const char* tracePath="ux0:data/CelestiaVita/trace.enable";
const char* syncPath="ux0:data/CelestiaVita/gpu-sync.enable";
const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -/#";
const uint32_t originalBindings[11]={Up,Down,Left,Right,Cross,Circle,Square,Triangle,L,R,Select};
const char* buttonNames[11]={"UP","DOWN","LEFT","RIGHT","X","O","SQUARE","TRIANGLE","L","R","SELECT"};
bool exists(const char* p){FILE* f=std::fopen(p,"rb");if(!f)return false;std::fclose(f);return true;}
void toggle(const char* p){if(exists(p))unlink(p);else{FILE* f=std::fopen(p,"wb");if(f)std::fclose(f);}}
float distance(float x,float y,float a,float b){return std::hypot(x-a,y-b);}
}
NavigationUI::NavigationUI(CelestiaCore& c):core(c),lang(systemLanguage()){readPrefs();readFavorites();setLocaleLanguage(lang);std::ifstream f("ux0:data/CelestiaVita/auto-update.enable");autoUpdates=f.good(); }
std::string NavigationUI::tr(const char* en,const char* pt)const{return lang==1?pt:localText(en,lang); }
void NavigationUI::readPrefs(){
    std::ifstream f(prefPath);unsigned l=lang;
    float a=1,b=1,c=1;bool x=false,y=false;
    if(f>>l>>a>>b>>c>>x>>y){
        autoLanguage=l==99;lang=autoLanguage?systemLanguage():std::min(l,5u);
        sensitivity=std::max(0.5f,std::min(a,2.0f));
        zoomSensitivity=std::max(0.5f,std::min(b,2.0f));
        touchSensitivity=std::max(0.5f,std::min(c,2.0f));invX=x;invY=y;
        std::string version;uint32_t tmp[11]={},seen=0;bool valid=true;
        if(f>>version && version=="B15"){for(unsigned i=0;i<11;++i){if(!(f>>tmp[i])||std::find(originalBindings,originalBindings+11,tmp[i])==originalBindings+11||(seen&tmp[i])){valid=false;break;}seen|=tmp[i];}if(valid)std::copy(tmp,tmp+11,bindings);}
    }
}
void NavigationUI::savePrefs(){std::ofstream f(prefPath);f<<(autoLanguage?99:lang)<<' '<<sensitivity<<' '<<zoomSensitivity<<' '<<touchSensitivity<<' '<<invX<<' '<<invY<<" B15";for(auto b:bindings)f<<' '<<b;f<<'\n';}
void NavigationUI::resetBindings(){std::copy(originalBindings,originalBindings+11,bindings);}
uint32_t NavigationUI::mapped(uint32_t physical)const{uint32_t logical=physical&Start;for(unsigned i=0;i<11;++i)if(physical&bindings[i])logical|=originalBindings[i];return logical;}
std::string NavigationUI::bindingName(unsigned i)const{for(unsigned j=0;j<11;++j)if(bindings[i]==originalBindings[j])return buttonNames[j];return "?";}
void NavigationUI::setObjectMode(bool value){
    objectMode=value;
    auto& sim=*core.getSimulation();
    if(!value){sim.setTrackedObject(Selection());sim.setFrame(ObserverFrame::Universal,Selection());}
    else if(!sim.getSelection().empty())sim.follow();
    core.setViewChanged();
    log(value?"NAV object mode":"NAV camera mode");
}
void NavigationUI::prepareOrbit(){auto& sim=*core.getSimulation();const auto s=sim.getSelection();if(!s.empty()&&sim.getFrame()->getRefObject()!=s)sim.follow();}
void NavigationUI::moveView(float dx,float dy){if(objectMode)prepareOrbit();core.mouseMove(dx,dy,objectMode?CelestiaCore::RightButton:CelestiaCore::LeftButton);}
void NavigationUI::pinchView(float amount){if(objectMode&&!core.getSimulation()->getSelection().empty()){prepareOrbit();core.getSimulation()->changeOrbitDistance(amount*zoomSensitivity);core.setViewChanged();}else zoom(amount);}
void NavigationUI::openWeb(const std::string& url){
    if(url.compare(0,8,"https://")!=0&&url.compare(0,7,"http://")!=0)return;
    close();int rc=sceAppMgrLaunchAppByUri(0xFFFFF,url.c_str());
    if(rc<0){core.flash(tr("Browser launch failed","Falha ao abrir navegador"));log("WEB launch failed");}
}
void NavigationUI::exportView(){close();Url url(&core);std::ofstream out("ux0:data/CelestiaVita/shared-view.txt");out<<url.getAsString()<<'\n';out.flush();if(out)core.flash(tr("View exported to shared-view.txt","Visão exportada em shared-view.txt"));else core.flash(tr("Export failed","Falha na exportação"));}
void NavigationUI::findEclipses(bool lunar){
    eclipseRows.clear();eclipseTimes.clear();auto& sim=*core.getSimulation();
    const auto* system=sim.getNearestSolarSystem();
    if(!system||system->getStar()->getCatalogNumber()!=0){eclipseRows.push_back(tr("Visit the Solar System first","Visite primeiro o Sistema Solar"));open(EclipseResults);return;}
    const double now=sim.getTime();EclipseFinder finder(&core,"Earth",lunar?Eclipse::Moon:Eclipse::Solar,now,now+366.0);
    const auto& events=finder.getEclipses();
    for(const auto& e:events){if(e.date&&e.body&&e.startTime>0&&eclipseRows.size()<128){astro::Date date=astro::TDBtoUTC(e.startTime);char b[96];std::snprintf(b,sizeof(b),"%04d-%02d-%02d %02d:%02d UTC",date.year,date.month,date.day,date.hour,date.minute);eclipseRows.push_back(std::string(b)+" | "+e.planete+" / "+e.sattelite);eclipseTimes.push_back((e.startTime+e.endTime)*0.5);}delete e.date;}
    if(eclipseRows.empty())eclipseRows.push_back(tr("No eclipses found","Nenhum eclipse encontrado"));open(EclipseResults);
}
void NavigationUI::toggleAutoUpdates(){
    const char* path="ux0:data/CelestiaVita/auto-update.enable";
    if(autoUpdates){unlink(path);autoUpdates=false;if(autoUpdateJob)addon.cancel();}
    else{std::ofstream f(path);f<<"enabled\n";f.flush();autoUpdates=f.good();autoUpdateAttempted=false;}
}
void NavigationUI::showOnline(AddonManager::Job job,const std::string& id,Page back){onlineBack=back;lastOnline=job;startAddonJob(job,id);}
void NavigationUI::startAddonJob(AddonManager::Job job,const std::string& id){
    if(autoUpdateJob){addon.cancel();addonStatus=tr("Automatic update cancelling","Cancelando atualização automática");return;}
    if(job<AddonManager::Wiki)lastOnline=AddonManager::Idle;
    static const char* languages[]={"en","pt_BR","es","fr","it","de"};
    addonStatus.clear();if(addon.start(job,id,languages[std::min(lang,5u)]))open(AddonTransfer);else{addonStatus=addon.error();open(AddonStore);}
}
void NavigationUI::beginAddonInput(){
    addonInput=true;std::fill(imeTitle,imeTitle+64,0);std::fill(imeInitial,imeInitial+65,0);std::fill(imeText,imeText+65,0);
    const char* prompt=lang==1?"ID do complemento":"Add-on ID";for(unsigned i=0;prompt[i]&&i<63;++i)imeTitle[i]=prompt[i];
    SceImeDialogParam p;sceImeDialogParamInit(&p);p.title=imeTitle;p.initialText=imeInitial;p.inputTextBuffer=imeText;p.maxTextLength=64;p.dialogMode=SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;p.textBoxMode=SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    imeActive=sceImeDialogInit(&p)>=0;if(!imeActive){addonInput=false;addonStatus=tr("Keyboard unavailable","Teclado indisponível");}
}
void NavigationUI::beginSearch(){
    searchBack=page;query.clear();letter=0;open(Search);
    const std::string title=tr("Search catalog","Pesquisar catalogo");
    std::fill(imeTitle,imeTitle+64,0);std::fill(imeInitial,imeInitial+65,0);std::fill(imeText,imeText+65,0);
    // The title uses ASCII to avoid truncating a multibyte character.
    const char* prompt=lang==1?"Pesquisar catalogo":"Search catalog";
    for(unsigned i=0;prompt[i]&&i<63;++i)imeTitle[i]=(unsigned char)prompt[i];
    SceImeDialogParam p;sceImeDialogParamInit(&p);
    p.title=imeTitle;p.initialText=imeInitial;p.inputTextBuffer=imeText;p.maxTextLength=64;
    p.dialogMode=SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;p.textBoxMode=SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    int rc=sceImeDialogInit(&p);imeActive=rc>=0;
    if(!imeActive)log("IME init failed; legacy search fallback");
}
void NavigationUI::pollSearch(){
    if(sceImeDialogGetStatus()!=SCE_COMMON_DIALOG_STATUS_FINISHED)return;
    SceImeDialogResult r{};const int rc=sceImeDialogGetResult(&r);sceImeDialogTerm();imeActive=false;
    if(addonInput){addonInput=false;if(rc>=0&&r.button==SCE_IME_DIALOG_BUTTON_ENTER){std::string id;for(unsigned i=0;i<64&&imeText[i];++i)if(imeText[i]<128)id+=char(imeText[i]);auto parsed=addonIdFrom(id);if(!parsed.empty())startAddonJob(AddonManager::Metadata,parsed);else addonStatus=tr("Invalid add-on ID","ID de complemento inválido");}return;}
    if(rc<0||r.button!=SCE_IME_DIALOG_BUTTON_ENTER){goAfterSearch=false;open(searchBack);return;}
    query.clear();
    for(unsigned i=0;i<64&&imeText[i];++i){
        uint32_t c=imeText[i];
        if(c>=0xd800&&c<=0xdbff&&i+1<64&&imeText[i+1]>=0xdc00&&imeText[i+1]<=0xdfff)c=0x10000+((c-0xd800)<<10)+(imeText[++i]-0xdc00);
        else if(c>=0xd800&&c<=0xdfff)c=0xfffd;
        if(c<0x80)query+=char(c);
        else if(c<0x800){query+=char(0xc0|(c>>6));query+=char(0x80|(c&63));}
        else if(c<0x10000){query+=char(0xe0|(c>>12));query+=char(0x80|((c>>6)&63));query+=char(0x80|(c&63));}
        else{query+=char(0xf0|(c>>18));query+=char(0x80|((c>>12)&63));query+=char(0x80|((c>>6)&63));query+=char(0x80|(c&63));}
    }
    log("IME native search confirmed");search();
}
void NavigationUI::readFavorites(){std::ifstream f(favPath);std::string s;while(std::getline(f,s)&&favorites.size()<128)if(!s.empty()&&s.size()<256)favorites.push_back(s);}
void NavigationUI::saveFavorite(){
    Selection sel=core.getSimulation()->getSelection();if(sel.empty())return;
    std::string key=sel.getName();
    auto it=std::find(favorites.begin(),favorites.end(),key);
    if(it!=favorites.end())favorites.erase(it);else if(favorites.size()<128)favorites.push_back(key);
    std::ofstream f(favPath);for(const auto& s:favorites)f<<s<<'\n';
}
namespace {
std::string catalogKey(const std::string& label){
    auto p=label.rfind(" | ");return p==std::string::npos?label:label.substr(p+3);
}
std::string folded(std::string s){for(auto& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
std::string normalizedName(const std::string& text){
    const std::string low=folded(text);
    if(low=="via lactea"||low=="via láctea")return "Milky Way";
    if(low=="pleiades"||low=="plêiades")return "Pleiades";
    if(low=="terra")return "Earth";
    if(low=="lua")return "Moon";
    if(low=="mercúrio"||low=="mercurio")return "Mercury";
    if(low=="vênus"||low=="venus")return "Venus";
    if(low=="marte")return "Mars";
    if(low=="júpiter"||low=="jupiter")return "Jupiter";
    if(low=="saturno")return "Saturn";
    if(low=="urano")return "Uranus";
    if(low=="netuno")return "Neptune";
    if(low=="plutão"||low=="plutao")return "Pluto";
    if(low=="andrômeda"||low=="andromeda")return "M 31";
    if(low=="voyager1")return "Voyager 1";
    if(low=="voyager2")return "Voyager 2";
    if(low=="estação espacial internacional"||low=="estacao espacial internacional")return "ISS";
    for(const char* prefix:{"m","ngc","ic","hip","hd","sao"}){
        const std::string p=prefix;
        if(low.size()>p.size()&&low.compare(0,p.size(),p)==0&&std::isdigit(static_cast<unsigned char>(low[p.size()])))return text.substr(0,p.size())+" "+text.substr(p.size());
    }
    return text;
}
}
Selection NavigationUI::resolve(const std::string& label) const{
    const std::string key=normalizedName(catalogKey(label));
    auto& sim=*core.getSimulation();
    {
        auto* db=sim.getUniverse()->getDSOCatalog();
        if(db){auto* d=db->find(key);if(d)return Selection(d);}
    }
    if(!key.empty()&&key[0]=='#'){
        auto* stars=sim.getUniverse()->getStarCatalog();
        char* end=nullptr;unsigned long id=std::strtoul(key.c_str()+1,&end,10);
        if(stars&&end&&end!=key.c_str()+1&&!*end){if(auto* star=stars->find((uint32)id))return Selection(star);}
    }
    Selection s=sim.findObjectFromPath(key,true);
    if(s.empty())s=sim.findObject(key,true);
    return s;
}
const std::vector<std::string>& NavigationUI::objects()const{
    if(category>=9)return favorites;
    auto& v=catalogLists[category];
    auto* universe=core.getSimulation()->getUniverse();
    auto* stars=universe->getStarCatalog();
    if(category==3){
        // Browse every resident star in small pages, not a giant RAM list.
        if(starPageCached==starPage)return v;
        v.clear();starPageCached=starPage;
        const unsigned count=stars?stars->vitaArchiveCount():0, pageSize=128;
        const unsigned first=starPage*pageSize;
        v.push_back(tr("Search catalog","Pesquisar catálogo"));
        if(starPage>0)v.push_back(tr("< Previous page","< Página anterior"));
        for(unsigned i=first;i<count&&i<first+pageSize;++i){
            uint32 id=0;if(stars->vitaArchiveId(i,id)){
                std::string key="#"+std::to_string(id),label;
                if(auto* names=stars->getNameDatabase()){auto it=names->getFirstNameIter(id);if(it!=names->getFinalNameIter()&&it->first==id)label=it->second;}
                if(label.empty()){
                    if(id==0)label="Sol";
                    else if(id<1000000)label="HIP "+std::to_string(id);
                    else if(id<=Star::MaxTychoCatalogNumber)label="TYC "+std::to_string(id%10000)+"-"+std::to_string((id%1000000000)/10000)+"-"+std::to_string(id/1000000000);
                }
                v.push_back(label.empty()?key:label+" | "+key);
            }
        }
        if(first+pageSize<count)v.push_back(tr("> Next page","> Próxima página"));
        return v;
    }
    if(catalogReady[category])return v;
    catalogReady[category]=true;
    if(category==5||category==6){
        auto* db=universe->getDSOCatalog();
        if(db)for(unsigned i=0;i<db->size();++i){
            auto* d=db->getDSO(i);
            const bool galaxy=std::strcmp(d->getObjTypeName(),"galaxy")==0;
            if((category==5)==galaxy){auto n=db->getDSOName(d);if(!n.empty())v.push_back(n);}
        }
    }else{
        auto* systems=universe->getSolarSystemCatalog();
        if(systems)for(const auto& pair:*systems){
            auto* system=pair.second;if(!system||!system->getStar())continue;
            auto* host=system->getStar();const bool solar=host->getCatalogNumber()==0;
            const std::string hostName=solar?"Sol":stars->getStarName(*host);
            std::function<void(PlanetarySystem*,const std::string&)> visit;
            visit=[&](PlanetarySystem* ps,const std::string& prefix){
                if(!ps)return;
                for(int i=0;i<ps->getSystemSize();++i){
                    Body* body=ps->getBody(i);if(!body)continue;
                    const int cls=body->getClassification();
                    const bool planet=cls&Body::Planet, dwarf=cls&Body::DwarfPlanet;
                    const bool moon=cls&(Body::Moon|Body::MinorMoon), small=cls&(Body::Asteroid|Body::Comet);
                    const bool spacecraft=cls&Body::Spacecraft;
                    const std::string path=prefix+"/"+body->getName();
                    bool include=(category==0&&solar&&planet)||(category==1&&dwarf)||(category==2&&moon)||(category==4&&!solar&&planet)||(category==7&&small)||(category==8&&spacecraft);
                    if(include)v.push_back(body->getName()+" | "+path);
                    visit(body->getSatellites(),path);
                }
            };
            visit(system->getPlanets(),hostName);
        }
    }
    std::sort(v.begin(),v.end());
    v.erase(std::unique(v.begin(),v.end()),v.end());
    if(category==5){auto it=std::find(v.begin(),v.end(),"Milky Way");if(it!=v.end())std::rotate(v.begin(),it,it+1);}
    v.insert(v.begin(),tr("Search catalog","Pesquisar catálogo"));
    char msg[100];std::snprintf(msg,sizeof(msg),"CATALOG_UI category=%u objects=%u",category,(unsigned)v.size());log(msg);
    return v;
}
std::string NavigationUI::title()const{
    switch(page){
        case Overlay:return "";
        case Sidebar:return tr("Menu","Menu");
        case RocketSelect:return tr("Rocket flight - choose vehicle","Modo foguete - escolha a nave");
        case RocketModels:return tr("Choose flight model","Escolher modelo de voo");
        case Scripts:return tr("Script control","Controle do script");
        case Addons:return tr("Installed add-ons","Complementos instalados");
        case AddonStore:return tr("Get add-ons","Obter complementos");
        case AddonDetail:return tr("Add-on details","Detalhes do complemento");
        case AddonTransfer:return tr("Download manager","Gerenciador de downloads");
        case AddonRestart:return lastOnline==AddonManager::Trajectories||lastOnline==AddonManager::Asteroids||lastOnline==AddonManager::Comets||lastOnline==AddonManager::Exoplanets?tr("Restart to load updated catalog?","Reiniciar para carregar o catálogo atualizado?"):tr("Restart now to view the add-on?","Deseja reiniciar agora para ver o complemento?");
        case OnlineHub:return tr("Online content","Conteúdo online");
        case OnlineContent:return tr("Online library","Biblioteca online");
        case Guides:return tr("Guided tours","Visitas guiadas");
        case GuideSteps:return tr("Select a destination","Selecione um destino");
        case Eclipses:return tr("Eclipse finder","Buscador de eclipses");
        case EclipseResults:return tr("Eclipse results","Resultados de eclipses");
        case Info:{auto s=core.getSimulation()->getSelection();return s.empty()?tr("No object selected","Nenhum astro selecionado"):s.getName();}
        case Camera:return tr("Camera control","Controle da câmera");
        case Speed:return tr("Speed control","Controle de velocidade");
        case Subsystem:return tr("Subsystem","Subsistema");
        case Pause:return tr("Time control","Controle do tempo");
        case Catalog:return tr("Celestial objects","Objetos celestes");
        case Objects:return tr("Select an object","Selecione um astro");
        case Search:return tr("Search by name","Procurar por nome");
        case Results:return tr("Search results","Resultados da busca");
        case Favorites:return tr("Favorites","Favoritos");
        case Settings:return tr("Settings","Configurações");
        case Navigation:return tr("Navigation","Navegação");
        case Controls:return tr("Button guide","Guia de botões");
        case Remap:return tr("Customize controls","Personalizar controles");
        case Capture:return tr("Press a new button","Pressione o novo botão");
        case Restore:return tr("Restore original controls","Restaurar controles originais");
        case Language:return tr("Language","Idioma");
        case Advanced:return tr("Advanced diagnostics","Configurações avançadas");
        case Logs:return tr("Current session log","Log da sessao atual");
        case About:return tr("About","Sobre");
        case Exit:return tr("Exit Celestia?","Sair do Celestia?");
        default:return "";
    }
}
std::vector<std::string> NavigationUI::rows()const{
    switch(page){
        case Overlay:return {objectMode?tr("Object mode","Modo de objeto"):tr("Camera mode","Modo de câmera"),tr("Information","Informações"),tr("Search","Pesquisar"),tr("Menu","Menu"),tr("Close","Fechar")};
        case Sidebar:return {tr("Settings","Configurações"),tr("Share","Compartilhar"),tr("Search","Pesquisar"),tr("Home object","Objeto inicial"),tr("Go to object","Ir para objeto"),tr("Camera control","Controle da câmera"),tr("Time control","Controle do tempo"),tr("Script control","Controle do script"),tr("Speed control","Controle de velocidade"),tr("Browser","Navegador"),tr("Favorites","Favoritos"),tr("Eclipse finder","Buscador de eclipses"),tr("Installed add-ons","Complementos instalados"),tr("Get add-ons","Obter complementos"),tr("News archive","Arquivo de notícias"),tr("Send feedback","Enviar comentários"),tr("Help","Ajuda"),tr("Exit","Sair"),tr("Online content","Conteúdo online"),tr("Rocket flight","Modo foguete")};
        case RocketSelect:{std::vector<std::string> v;for(unsigned i=0;i<hangar::count();++i){auto s=hangar::ship(i);v.push_back(std::string(flight::profile(i).name)+(*s.id?(addon.flightInstalled(s.id)?" [OK]":" [DL]"):""));}return v;}
        case RocketModels:{std::vector<std::string> v{tr("Fly with simplified model","Voar com modelo simplificado")};for(const auto& a:hangarAssets)v.push_back(a.file);return v;}
        case Info:return {tr("Select","Selecionar"),tr("Go to","Ir para"),tr("Center","Centralizar"),tr("Follow","Seguir"),tr("Chase","Perseguir"),tr("Track","Rastrear"),tr("Sync orbit","Sincronizar órbita"),tr("Lock","Fixar"),tr("Land","Pousar"),tr("Add-ons","Complementos"),tr("Online info","Info online"),tr("Subsystem","Subsistema"),tr("Mark","Marcar")};
        case Camera:return {tr("Object mode","Modo de objeto"),tr("Camera mode","Modo de câmera"),tr("Center","Centralizar"),tr("Follow","Seguir"),tr("Track","Rastrear")};
        case Scripts:{std::vector<std::string> v{tr("Stop script","Parar script")};for(const auto& f:scriptFiles){auto i=f.rfind('/');v.push_back(f.substr(i==std::string::npos?0:i+1));}return v;}
        case Addons:return addonFiles;
        case AddonStore:{std::vector<std::string> v{tr("Refresh catalog","Atualizar catálogo"),tr("Enter add-on ID","Digitar ID do complemento")};if(!addonStatus.empty())v.push_back(addonStatus);for(const auto& e:addon.entries())v.push_back(e.name+(addon.installed(e.id)?" [OK]":""));return v;}
        case AddonDetail:{const auto& e=addon.item();return {(rocketDownload?addon.flightInstalled(e.id):addon.installed(e.id))?tr("Already installed","Já instalado"):tr("Download and install","Baixar e instalar"),e.name,e.description,e.id,tr("Vita compatibility not guaranteed","Compatibilidade com Vita não garantida")};}
        case AddonTransfer:{unsigned b=addon.received(),t=addon.total();char msg[96];std::snprintf(msg,sizeof(msg),"%.2f / %.2f MiB",b/1048576.0,t/1048576.0);return {tr("Cancel","Cancelar"),tr("Working...","Processando..."),msg};}
        case AddonRestart:return {tr("Yes","Sim"),tr("Later","Depois")};
        case OnlineHub:return {tr("Get add-ons","Obter complementos"),tr("NASA astronomy news","Notícias astronômicas NASA"),tr("Exoplanet archive","Catálogo de exoplanetas"),tr("Asteroid archive","Catálogo de asteroides"),tr("Comet archive","Catálogo de cometas"),tr("Refresh Voyager trajectories","Atualizar trajetórias Voyager"),tr("Guided tours","Visitas guiadas"),tr("Check app updates","Verificar atualizações"),tr("Online info","Info online"),std::string(tr("Automatic update download","Download automático de atualizações"))+": "+(autoUpdates?tr("On","Ativado"):tr("Off","Desativado"))};
        case OnlineContent:{std::vector<std::string> v;if(lastOnline==AddonManager::UpdateCheck&&addon.updateReady())v.push_back(tr("Download verified update","Baixar atualização verificada"));if(((lastOnline==AddonManager::Asteroids||lastOnline==AddonManager::Comets)&&!addon.smallBodyEntries().empty())||(lastOnline==AddonManager::Exoplanets&&!addon.exoplanetEntries().empty()))v.push_back(tr("Import compatible objects","Importar astros compatíveis"));if(!addonStatus.empty())v.push_back(addonStatus);if(addon.cached())v.push_back(tr("Offline cached copy","Cópia salva offline"));const auto& r=addon.onlineRows();v.insert(v.end(),r.begin(),r.end());return v;}
        case Guides:return {tr("Solar System tour","Passeio pelo Sistema Solar"),tr("Moons of Jupiter","Luas de Júpiter"),tr("Voyager missions","Missões Voyager"),tr("Deep sky tour","Passeio pelo céu profundo")};
        case GuideSteps:{static const char* const tours[][9]={{"Sol/Mercury","Sol/Venus","Sol/Earth","Sol/Mars","Sol/Jupiter","Sol/Saturn","Sol/Uranus","Sol/Neptune",nullptr},{"Sol/Jupiter","Sol/Jupiter/Io","Sol/Jupiter/Europa","Sol/Jupiter/Ganymede","Sol/Jupiter/Callisto",nullptr},{"Sol/Voyager 1","Sol/Voyager 2",nullptr},{"M31","M42","M45","M51",nullptr}};std::vector<std::string> v;for(const auto* name:tours[std::min(guideIndex,3u)]){if(!name)break;v.push_back(name);}return v;}
        case Eclipses:return {tr("Solar eclipses - next year","Eclipses solares - próximo ano"),tr("Lunar eclipses - next year","Eclipses lunares - próximo ano")};
        case EclipseResults:return eclipseRows;
        case Speed:return {tr("Stop","Parar"),tr("Increase speed","Aumentar velocidade"),tr("Decrease speed","Diminuir velocidade"),tr("Reverse direction","Inverter direção"),tr("Speed: ","Velocidade: ")+std::to_string(astro::microLightYearsToKilometers(core.getSimulation()->getTargetSpeed()))+" km/s"};
        case Subsystem:{std::vector<std::string> v;auto s=core.getSimulation()->getSelection();PlanetarySystem* ps=nullptr;if(s.body())ps=s.body()->getSatellites();else if(s.star()){auto system=core.getSimulation()->getUniverse()->getSolarSystem(s.star());if(system)ps=system->getPlanets();} if(ps)for(int i=0;i<ps->getSystemSize();++i){auto b=ps->getBody(i);if(b)v.push_back(b->getName()+" | "+s.getName()+"/"+b->getName());}return v;}
        case Pause:return {tr("Continue","Continuar"),tr("Search celestial objects","Procurar objeto celeste"),tr("Favorites","Favoritos"),tr("Synchronize real time","Sincronizar horário real"),tr("Time speed: normal 1x","Velocidade do tempo: normal 1x"),tr("Clock: ","Relógio: ")+(localClock?tr("Local","Local"):"UTC"),tr("Settings","Configurações"),tr("Button guide","Guia de botões"),tr("Exit","Sair"),tr("Pause / resume time","Pausar / retomar tempo"),tr("Accelerate time","Acelerar tempo"),tr("Slow down time","Desacelerar tempo"),tr("Reverse time","Inverter tempo")};
        case Catalog:return {tr("Search by name","Pesquisar por nome"),tr("Solar System","Planetas do Sistema Solar"),tr("Dwarf planets","Planetas anões"),tr("Moons","Satélites naturais"),tr("Stars","Estrelas"),tr("Exoplanets","Exoplanetas"),tr("Galaxies","Galáxias"),tr("Star clusters","Aglomerados estelares"),tr("Comets and asteroids","Cometas e asteroides"),tr("Spacecraft and probes","Naves e sondas espaciais")};
        case Objects:return objects();
        case Search:return {tr("Name: ","Nome: ")+query,tr("Character: ","Caractere: ")+alphabet[letter],tr("Add character","Adicionar caractere"),tr("Delete character","Apagar caractere"),tr("Search now","Pesquisar")};
        case Results:{auto v=matches;v.insert(v.begin(),tr("Search again","Pesquisar novamente"));if(matches.empty())v.push_back(tr("No matches","Nenhum resultado"));return v;}
        case Favorites:{auto v=favorites;v.insert(v.begin(),tr("Add/remove current object","Adicionar/remover astro atual"));return v;}
        case Settings:return {tr("Navigation","Navegação"),tr("Customize controls","Personalizar controles"),tr("Controls","Controles"),tr("Language","Idioma"),tr("Advanced settings","Configurações avançadas"),tr("About","Sobre")};
        case Navigation:{
            char a[32],b[32],c[32];std::snprintf(a,sizeof(a),"%.1fx",sensitivity);std::snprintf(b,sizeof(b),"%.1fx",zoomSensitivity);std::snprintf(c,sizeof(c),"%.1fx",touchSensitivity);
            return {tr("Stick sensitivity: ","Sensibilidade analógicos: ")+a,tr("Zoom sensitivity: ","Sensibilidade zoom: ")+b,tr("Touch sensitivity: ","Sensibilidade touch: ")+c,tr("Invert X: ","Inverter X: ")+(invX?"ON":"OFF"),tr("Invert Y: ","Inverter Y: ")+(invY?"ON":"OFF"),tr("Reset defaults","Restaurar padrão")};
        }
        case Controls:return {tr("Left stick: orbit target","Analógico esquerdo: orbitar"),tr("Right stick: camera / zoom","Analógico direito: câmera / zoom"),bindingName(8)+" / "+bindingName(9)+": "+tr("previous / next object","astro anterior / próximo"),bindingName(4)+": "+tr("travel","viajar"),bindingName(5)+": "+tr("cancel travel","cancelar viagem"),bindingName(6)+": "+tr("center","centralizar"),bindingName(7)+": "+tr("track / hold: surface","seguir / segurar: superfície"),bindingName(0)+" / "+bindingName(1)+": "+tr("time + / -","tempo + / -"),bindingName(2)+" / "+bindingName(3)+": "+tr("reverse / normal","inverter / normal"),bindingName(10)+": "+tr("catalog","catálogo"),bindingName(10)+" + "+bindingName(1)+": "+tr("pause time","pausar tempo"),tr("Touch: drag, pinch, double tap","Touch: arrastar, pinça, toque duplo"),"START: "+tr("pause menu","menu de pausa")};
        case Remap:return {tr("Time faster","Acelerar tempo")+" : "+bindingName(0),tr("Time slower","Desacelerar tempo")+" : "+bindingName(1),tr("Reverse time","Inverter tempo")+" : "+bindingName(2),tr("Normal time","Tempo normal")+" : "+bindingName(3),tr("Travel","Viajar")+" : "+bindingName(4),tr("Cancel travel","Cancelar viagem")+" : "+bindingName(5),tr("Center","Centralizar")+" : "+bindingName(6),tr("Track / hold surface","Seguir / segurar superfície")+" : "+bindingName(7),tr("Previous object","Astro anterior")+" : "+bindingName(8),tr("Next object","Próximo astro")+" : "+bindingName(9),tr("Catalog","Catálogo")+" : "+bindingName(10),tr("Restore original controls","Restaurar controles originais")};
        case Capture:return {tr("Current: ","Atual: ")+bindingName(remapIndex),tr("Conflicting buttons will swap","Botões em conflito serão trocados"),tr("START: cancel","START: cancelar")};
        case Restore:return {tr("No","Não"),tr("Yes, restore","Sim, restaurar")};
        case Language:return {tr("System language (auto)","Idioma do sistema (auto)"),"English","Português (Brasil)","Español","Français","Italiano","Deutsch"};
        case Advanced:return {tr("View logs","Visualizar logs"),tr("Detailed trace (restart): ","Log detalhado (reiniciar): ")+(exists(tracePath)?"ON":"OFF"),tr("GPU sync test (restart): ","Teste sincronização GPU (reiniciar): ")+(exists(syncPath)?"ON":"OFF"),tr("Multicore: automatic","Multicore: automático"),tr("CPU3: automatic when available","CPU3: automático se disponível"),tr("Restore diagnostic defaults","Restaurar diagnóstico padrão")};
        case Logs:return logLines;
        case About:return {"Celestia Vita B29","Celestia 1.6.4 / GPL-2.0-or-later","PS Vita / 960 x 544",tr("Native astronomy simulator","Simulador astronômico nativo"),tr("Original Celestia Development Team","Equipe original Celestia"),tr("Vita port / Cangacodev","Port Vita / Cangacodev"),"github.com/joaopedr00000/CelestiaVita"};
        case Exit:return {tr("No","Não"),tr("Yes, exit","Sim, sair")};
        default:return {};
    }
}
std::string NavigationUI::footer()const{if(page==RocketSelect)return tr("X Fly   Square Download   O Back","X Voar   Quadrado Baixar   O Voltar");return page==Search?tr("Left/Right: character   X: add   Triangle: search","Esq/Dir: caractere   X: adicionar   Triângulo: buscar"):tr("X Select   O Back   L/R Page   Drag to scroll","X Selecionar   O Voltar   L/R Página   Arraste para rolar");}
void NavigationUI::open(Page p){
    if(p!=OnlineContent)menuPhoto("");
    if(page==None){savedPause=core.getSimulation()->getPauseState();core.getSimulation()->setPauseState(true);log("MENU pause entered");}
    page=p;row=p==Overlay?4:0;menuFirst=0;menuTouch=false;menuDrag=false;menuCarry=0;
    if(p==Logs){logLines=diagnosticLogRows();row=0;}
    if(p==Scripts){scriptFiles.clear();for(const char* dir:{"app0:scripts","ux0:data/CelestiaVita/scripts"}){DIR* d=opendir(dir);if(!d)continue;while(auto* e=readdir(d)){std::string f=e->d_name;if(f.size()>4&&(f.substr(f.size()-4)==".cel"||(f.size()>5&&f.substr(f.size()-5)==".celx")))scriptFiles.push_back(std::string(dir)+"/"+f);}closedir(d);}std::sort(scriptFiles.begin(),scriptFiles.end());}
    if(p==Addons){addonFiles.clear();for(const char* dir:{"app0:extras-standard","app0:extras","ux0:data/CelestiaVita/extras"}){DIR* d=opendir(dir);if(!d)continue;while(auto* e=readdir(d)){std::string f=e->d_name;if(f.empty()||f[0]=='.')continue;addonFiles.push_back(f+" | "+dir);}closedir(d);}std::sort(addonFiles.begin(),addonFiles.end());if(addonFiles.empty())addonFiles.push_back(tr("No add-ons found","Nenhum complemento encontrado"));}
}
void NavigationUI::close(){menuPhoto("");menuTouch=false;menuDrag=false;page=None;core.getSimulation()->setPauseState(savedPause);core.vitaResetClock();triangleStart=0;triangleLong=false;touchMoved=true;touchPinched=true;log("MENU resumed");}
void NavigationUI::back(){
    switch(page){
        case Overlay:close();break;
        case Sidebar:case Info:open(Overlay);break;
        case RocketSelect:open(Sidebar);break;
        case RocketModels:open(RocketSelect);row=hangarProfile;break;
        case Camera:case Speed:case Pause:case Scripts:case Eclipses:open(Sidebar);break;
        case Addons:open(addonBack);break;
        case AddonStore:open(Sidebar);break;
        case AddonDetail:if(rocketDownload){rocketDownload=false;open(RocketSelect);row=hangarProfile;}else open(AddonStore);break;
        case AddonRestart:if(rocketDownload){rocketDownload=false;open(RocketSelect);row=hangarProfile;}else open(lastOnline==AddonManager::Idle?AddonStore:OnlineHub);break;
        case AddonTransfer:addon.cancel();break;
        case OnlineHub:open(Sidebar);break;
        case OnlineContent:open(onlineBack);break;
        case Guides:open(OnlineHub);break;
        case GuideSteps:open(Guides);break;
        case EclipseResults:open(Eclipses);break;
        case Subsystem:open(Info);break;
        case Catalog:if(catalogBack==None)close();else open(catalogBack);break;
        case Objects:open(Catalog);break;
        case Search:goAfterSearch=false;open(searchBack);break;
        case Controls:open(controlsBack);break;
        case Capture:case Restore:open(Remap);break;
        case Results:goAfterSearch=false;open(searchBack);break;
        case Favorites:open(favoritesBack);break;
        case Settings:open(settingsBack);break;
        case Exit:open(Sidebar);break;
        case Logs:open(Advanced);break;
        default:open(Settings);break;
    }
}
void NavigationUI::choose(const std::string& name){
    auto& sim=*core.getSimulation();
    Selection s=resolve(name);
    if(s.empty()){core.flash(tr("Object unavailable","Astro indisponível"));log(("NAV missing "+name).c_str());return;}
    log(("NAV selection begin "+name).c_str());
    core.cancelScript();sim.setSelection(s);sim.getUniverse()->getStarCatalog()->vitaArchiveFocus(s.star());close();core.flash(s.getName());log(("NAV selected "+name).c_str());
    // A galaxy containing the observer has no safe exterior view at this position.
    // Schedule the existing real overview journey rather than centering from inside.
    const double d=astro::microLightYearsToKilometers((sim.getObserver().getPosition()-s.getPosition(sim.getTime())).length());
    if(s.deepsky()){
        const double bound=s.deepsky()->getBoundingSphereRadius()*9460730472580.8;
        if(std::isfinite(d)&&std::isfinite(bound)&&bound>0){
            log(d<=bound?"NAV DSO interior: automatic exterior overview":"NAV DSO selection: automatic overview");
            go();return;
        }
        log("NAV invalid DSO bounds");
        return;
    }
    if(std::isfinite(d)&&d>1.05*s.radius())sim.centerSelection(0.5);
}
void NavigationUI::cycle(int delta){
    const auto& v=objects();if(v.empty())return;
    auto& sim=*core.getSimulation();
    if(v.size()<64)for(unsigned i=0;i<v.size();++i){Selection s=resolve(v[i]);if(!s.empty()&&s==sim.getSelection()){objectIndex=i;break;}}
    for(unsigned k=0;k<v.size();++k){
        objectIndex=(objectIndex+v.size()+delta)%v.size();
        if(category<9&&objectIndex==0)continue;
        if(category==3&&(v[objectIndex]==tr("< Previous page","< Página anterior")||v[objectIndex]==tr("> Next page","> Próxima página")))continue;
        Selection s=resolve(v[objectIndex]);
        if(!s.empty()){core.cancelScript();sim.setSelection(s);sim.getUniverse()->getStarCatalog()->vitaArchiveFocus(s.star());sim.centerSelection(0.5);core.flash(s.getName());return;}
    }
}
void NavigationUI::go(){
    auto& sim=*core.getSimulation();Selection s=sim.getSelection();if(s.empty())return;
    core.cancelScript();sim.cancelMotion();sim.setTargetSpeed(0);sim.setTrackedObject(Selection());
    if(s.deepsky()){
        // Use the radius directly in light years from the loaded DSO.
        const double radius=s.deepsky()->getRadius();
        if(!(radius>0.0)||!std::isfinite(radius)){log("NAV invalid DSO radius");return;}
        sim.follow();
        log("NAV deep sky overview begin");
        const double bound=s.deepsky()->getBoundingSphereRadius();
        const double overview=std::isfinite(bound)&&bound>0?std::max(radius*4.0,bound*1.25):radius*4.0;
        sim.gotoSelection(5.0,overview,Vec3f(0,1,0),ObserverFrame::Universal);
        log("NAV deep sky overview scheduled");
    }else if(s.body()&&s.body()->getClassification()!=Body::Invisible&&s.radius()>0&&std::isfinite(s.radius())){
        sim.follow();
        sim.gotoSelection(5.0,5.0*s.radius()/9460730472580.8,Vec3f(0,1,0),ObserverFrame::Universal);
        log("NAV illuminated body overview scheduled");
    }else core.charEntered('g');
}
void NavigationUI::track(){
    auto& sim=*core.getSimulation();const Selection s=sim.getSelection();
    if(s.empty())return;
    if(sim.getTrackedObject()==s){sim.setTrackedObject(Selection());log("NAV tracking off");return;}
    const double km=astro::microLightYearsToKilometers((sim.getObserver().getPosition()-s.getPosition(sim.getTime())).length());
    const double radius=s.radius();
    // Focus deep-sky objects and bodies at a safe, useful viewing distance.
    // The engine will resume tracking after the trip, avoiding a singular camera at transit.
    if(radius>0&&std::isfinite(km)&&(s.deepsky()||s.body()))go();
    sim.setTrackedObject(s);log("NAV tracking on");
}
void NavigationUI::synchronizeClock(){
    auto& sim=*core.getSimulation();const double t=currentTdb();
    if(!std::isfinite(t)||t<2440587.5){log("CLOCK invalid RTC");core.flash(tr("Invalid system clock","Relogio do sistema invalido"));return;}
    sim.setTime(t);savedPause=false;
    if(page!=None)close();else sim.setPauseState(false);
    sim.setTimeScale(1.0);updateClockZone(core,localClock);core.vitaResetClock();
    char msg[128];std::snprintf(msg,sizeof(msg),"CLOCK sync tdb=%.9f bias=%d rate=%.1f",sim.getTime(),core.getTimeZoneBias(),sim.getTimeScale());log(msg);
    core.flash(tr("Real time synchronized","Horario real sincronizado"));
}
void NavigationUI::surface(){
    auto& sim=*core.getSimulation();
    Selection s=sim.getSelection();
    if(!s.body()){core.flash(tr("Select a solid body","Selecione um corpo sólido"));return;}
    if(s.body()->getClassification()&Body::Spacecraft){core.flash(tr("No solid surface","Sem superfície sólida"));log("NAV spacecraft surface rejected");return;}
    // Gas/ice giants have no solid visible surface.
    const std::string name=s.getName();
    for(const char* p:{"Jupiter","Saturn","Uranus","Neptune"}){
        std::string suffix=std::string("/")+p;
        if(name.size()>=suffix.size()&&name.compare(name.size()-suffix.size(),suffix.size(),suffix)==0){
            core.flash(tr("No solid surface","Sem superfície sólida"));return;
        }
    }
    core.cancelScript();sim.geosynchronousFollow();sim.gotoSurface(5.0);log("NAV surface");
}
void NavigationUI::zoom(float amount){
    Observer* ob=core.getSimulation()->getActiveObserver();
    float f=ob->getFOV()*std::exp(amount*zoomSensitivity);
    ob->setFOV(std::max(0.0002f,std::min(2.09f,f)));
    core.setZoomFromFOV();if(core.getRenderer()->getRenderFlags()&Renderer::ShowAutoMag)core.setFaintestAutoMag();core.setViewChanged();
}
void NavigationUI::search(){
    matches.clear();
    if(!query.empty()){
        const std::string key=normalizedName(query),needle=folded(key);
        const unsigned saved=category;
        auto add=[&](const std::string& name){
            if(matches.size()>=128)return;
            Selection obj=resolve(name);
            if(obj.empty())return;
            // Deduplicate resolved objects, not merely their textual aliases.
            for(const auto& previous:matches)if(resolve(previous)==obj)return;
            matches.push_back(name);
        };
        if(!resolve(key).empty())add(key);
        // Named bodies and actual spacecraft get precedence over raw catalog IDs.
        for(unsigned c:{8u,0u,1u,2u,7u,4u,5u,6u}){
            if(matches.size()>=128)break;
            category=c;
            for(const auto& name:objects()){
                if(name==tr("Search catalog","Pesquisar catálogo"))continue;
                if(folded(name).find(needle)!=std::string::npos)add(name);
                if(matches.size()>=128)break;
            }
        }
        category=saved;
        if(matches.size()<128){
            auto completion=core.getSimulation()->getObjectCompletion(key,true);
            for(const auto& name:completion){add(name);if(matches.size()>=128)break;}
        }
    }
    open(Results);
}
void NavigationUI::activate(){
    switch(page){
        case Overlay:if(row==0){setObjectMode(!objectMode);modeToastUntil=inputTime+1600000;}else if(row==1)open(Info);else if(row==2)beginSearch();else if(row==3)open(Sidebar);else close();break;
        case Sidebar:switch(row){
            case 0:settingsBack=Sidebar;open(Settings);break;
            case 1:exportView();break;
            case 2:goAfterSearch=false;beginSearch();break;
            case 3:choose("Earth");go();break;
            case 4:goAfterSearch=true;beginSearch();break;
            case 5:open(Camera);break;
            case 6:open(Pause);break;
            case 7:open(Scripts);break;
            case 8:open(Speed);break;
            case 9:catalogBack=Sidebar;open(Catalog);break;
            case 11:open(Eclipses);break;
            case 12:addonBack=Sidebar;open(Addons);break;
            case 13:open(AddonStore);if(addon.entries().empty())startAddonJob(AddonManager::Catalog);break;
            case 14:showOnline(AddonManager::News,"",Sidebar);break;
            case 15:openWeb("https://github.com/joaopedr00000/CelestiaVita/issues");break;
            case 10:favoritesBack=Sidebar;open(Favorites);break;
            case 16:controlsBack=Sidebar;open(Controls);break;
            case 17:open(Exit);break;
            case 18:open(OnlineHub);break;
            case 19:open(RocketSelect);break;
            default:break;
        }break;
        case RocketSelect:{
            hangarProfile=row;hangarAssets=hangar::assets(row);
            log(("ROCKET hangar profile="+std::to_string(row)+" installed_models="+std::to_string(hangarAssets.size())).c_str());
            if(hangarAssets.empty()){startFlight(row);if(rocketActive&&*hangar::ship(rocketProfile).id)core.flash(tr("Simplified model; Square in hangar downloads original","Modelo simplificado; Quadrado no hangar baixa o original"),5.0);}
            else open(RocketModels);break;}
        case RocketModels:{
            const unsigned modelRow=row;startFlight(hangarProfile);
            if(rocketActive&&modelRow>0&&modelRow<=hangarAssets.size()){
                const auto& a=hangarAssets[modelRow-1];log(("ROCKET loading "+a.root+"/"+a.file).c_str());rocketThird=loadRocketModel(a.root,a.file);
                if(!rocketThird){loadRocketFallback(rocketProfile);rocketThird=rocketModelReady();core.flash(tr("Model unsupported; using simplified model","Modelo incompatível; usando modelo simplificado"),5.0);}
            }break;}
        case Info:{auto& sim=*core.getSimulation();auto s=sim.getSelection();if(s.empty())break;
            if(row==9){addonBack=Info;open(Addons);break;}
            if(row==11){open(Subsystem);break;}
            if(row==12){auto* u=sim.getUniverse();if(u->isMarked(s,1))u->unmarkObject(s,1);else u->markObject(s,MarkerRepresentation(MarkerRepresentation::Diamond,16,Color::White),1);core.getRenderer()->setRenderFlags(core.getRenderer()->getRenderFlags()|Renderer::ShowMarkers);close();break;}
            if(row==10){showOnline(AddonManager::Wiki,s.getName(),Info);break;}
            close();switch(row){case 0:break;case 1:go();break;case 2:sim.centerSelection();break;case 3:sim.follow();break;case 4:sim.chase();break;case 5:sim.setTrackedObject(s);break;case 6:sim.geosynchronousFollow();break;case 7:sim.phaseLock();break;case 8:surface();break;}break;}
        case Camera:if(row<2){setObjectMode(row==0);open(Overlay);row=0;modeToastUntil=inputTime+1600000;}else{auto& sim=*core.getSimulation();if(sim.getSelection().empty())break;close();if(row==2)sim.centerSelection();else if(row==3)sim.follow();else sim.setTrackedObject(sim.getSelection());}break;
        case Speed:if(row<4){auto& sim=*core.getSimulation();float v=sim.getTargetSpeed();if(row==0)sim.setTargetSpeed(0);else if(row==1)sim.setTargetSpeed(v==0?astro::kilometersToMicroLightYears(1.0f):v*2);else if(row==2)sim.setTargetSpeed(v*0.5f);else sim.setTargetSpeed(-v);close();}break;
        case Scripts:if(row==0){close();core.cancelScript();}else if(row-1<scriptFiles.size()){auto f=scriptFiles[row-1];close();core.cancelScript();core.runScript(f);}break;
        case Addons:break;
        case OnlineHub:switch(row){case 0:open(AddonStore);if(addon.entries().empty())startAddonJob(AddonManager::Catalog);break;case 1:showOnline(AddonManager::News);break;case 2:showOnline(AddonManager::Exoplanets);break;case 3:showOnline(AddonManager::Asteroids);break;case 4:showOnline(AddonManager::Comets);break;case 5:showOnline(AddonManager::Trajectories);break;case 6:open(Guides);break;case 7:showOnline(AddonManager::UpdateCheck);break;case 8:{auto s=core.getSimulation()->getSelection();if(!s.empty())showOnline(AddonManager::Wiki,s.getName());}break;case 9:toggleAutoUpdates();break;}break;
        case OnlineContent:if(row==0&&lastOnline==AddonManager::UpdateCheck&&addon.updateReady())showOnline(AddonManager::UpdateDownload);else if(row==0&&lastOnline==AddonManager::Exoplanets&&!addon.exoplanetEntries().empty()){
            std::vector<std::string> allowed;for(const auto& e:addon.exoplanetEntries()){auto host=resolve(e.host);if(host.star()&&(addon.exoplanetInstalled(e)||resolve(e.host+"/"+e.name).empty()))allowed.push_back(e.host+"/"+e.name);}
            try{unsigned count=addon.importExoplanets(allowed);if(count){open(AddonRestart);row=1;}else addonStatus=tr("No new compatible objects","Nenhum novo astro compatível");}catch(...){addonStatus=tr("Catalog write failed","Falha ao gravar catálogo");}
        }else if(row==0&&(lastOnline==AddonManager::Asteroids||lastOnline==AddonManager::Comets)&&!addon.smallBodyEntries().empty()){
            std::vector<std::string> allowed;for(const auto& b:addon.smallBodyEntries()){if(addon.smallBodyInstalled(b.id)||(resolve("Sol/"+b.name).empty()&&(b.designation.empty()||resolve("Sol/"+b.designation).empty())))allowed.push_back(b.id);}
            try{unsigned count=addon.importSmallBodies(allowed);if(count){open(AddonRestart);row=1;}else addonStatus=tr("No new compatible objects","Nenhum novo astro compatível");}catch(...){addonStatus=tr("Catalog write failed","Falha ao gravar catálogo");}
        }break;
        case Guides:guideIndex=row;open(GuideSteps);break;
        case GuideSteps:{auto v=rows();if(row<v.size()&&!resolve(v[row]).empty()){choose(v[row]);go();}}break;
        case AddonStore:if(row==0)startAddonJob(AddonManager::Catalog);else if(row==1)beginAddonInput();else{unsigned offset=addonStatus.empty()?2:3;if(row>=offset&&row-offset<addon.entries().size())startAddonJob(AddonManager::Metadata,addon.entries()[row-offset].id);}break;
        case AddonDetail:if(row==0&&!(rocketDownload?addon.flightInstalled(addon.item().id):addon.installed(addon.item().id)))startAddonJob(rocketDownload?AddonManager::InstallFlightModel:AddonManager::Install);break;
        case AddonTransfer:if(row==0)addon.cancel();break;
        case AddonRestart:if(row==0){savePrefs();flushLog();if(sceAppMgrLoadExec("app0:eboot.bin",nullptr,nullptr)<0){addonStatus=tr("Restart failed; reopen the app","Falha ao reiniciar; reabra o aplicativo");open(AddonStore);}}else open(lastOnline==AddonManager::Idle?AddonStore:OnlineHub);break;
        case Eclipses:findEclipses(row==1);break;
        case EclipseResults:if(row<eclipseTimes.size()){double t=eclipseTimes[row];auto& sim=*core.getSimulation();choose("Earth");sim.setTime(t);sim.setPauseState(true);go();}break;
        case Subsystem:{auto v=rows();if(row<v.size())choose(v[row]);break;}
        case Pause:if(row==0)close();else if(row==1){catalogBack=Pause;open(Catalog);}else if(row==2){favoritesBack=Pause;open(Favorites);}else if(row==3)synchronizeClock();else if(row==4){savedPause=false;close();core.getSimulation()->setTimeScale(1.0);}else if(row==5){localClock=!localClock;updateClockZone(core,localClock);}else if(row==6){settingsBack=Pause;open(Settings);}else if(row==7){controlsBack=Pause;open(Controls);}else if(row==8)open(Exit);else if(row==9){savedPause=!savedPause;close();}else if(row<13){auto& sim=*core.getSimulation();double v=sim.getTimeScale();savedPause=false;close();sim.setTimeScale(row==10?v*10:row==11?v/10:-v);}break;
        case Catalog:if(row==0){beginSearch();}else{category=row-1;objectIndex=0;if(category==3)starPage=0;open(Objects);}break;
        case Objects:{const auto& v=objects();if(row<v.size()){if(row==0){beginSearch();}else if(category==3&&v[row]==tr("< Previous page","< Página anterior")){--starPage;row=0;menuFirst=0;}else if(category==3&&v[row]==tr("> Next page","> Próxima página")){++starPage;row=0;menuFirst=0;}else{objectIndex=row;choose(v[row]);}}break;}
        case Search:if(row<=2){if(query.size()<48)query+=alphabet[letter];}else if(row==3){if(!query.empty())query.pop_back();}else search();break;
        case Results:if(row==0){open(searchBack);beginSearch();}else if(row-1<matches.size()){bool travel=goAfterSearch;goAfterSearch=false;choose(matches[row-1]);if(travel)go();}break;
        case Favorites:if(row==0)saveFavorite();else if(row<=favorites.size()){category=9;objectIndex=row-1;choose(favorites[row-1]);}break;
        case Settings:{Page p[]={Navigation,Remap,Controls,Language,Advanced,About};if(row<6){controlsBack=Settings;open(p[row]);}break;}
        case Remap:if(row<11){remapIndex=row;open(Capture);}else open(Restore);break;
        case Restore:if(row==1){resetBindings();savePrefs();}open(Remap);break;
        case Navigation:
            if(row==0)sensitivity=sensitivity>=2?0.5f:sensitivity+0.5f;
            if(row==1)zoomSensitivity=zoomSensitivity>=2?0.5f:zoomSensitivity+0.5f;
            if(row==2)touchSensitivity=touchSensitivity>=2?0.5f:touchSensitivity+0.5f;
            if(row==3)invX=!invX;if(row==4)invY=!invY;
            if(row==5){sensitivity=zoomSensitivity=touchSensitivity=1;invX=invY=false;}
            savePrefs();break;
        case Language:autoLanguage=row==0;lang=autoLanguage?systemLanguage():std::min(row-1,5u);setLocaleLanguage(lang);starPageCached=~0u;for(unsigned i=0;i<9;++i){catalogReady[i]=false;catalogLists[i].clear();}savePrefs();break;
        case Advanced:if(row==0)open(Logs);else if(row==1)toggle(tracePath);else if(row==2)toggle(syncPath);else if(row==5){unlink(tracePath);unlink(syncPath);}break;
        case Exit:if(row==1)quit=true;else open(Pause);break;
        default:break;
    }
}
void NavigationUI::keepRowVisible(unsigned count){
    const unsigned maxFirst=count>8?count-8:0;
    if(row<menuFirst)menuFirst=row;
    else if(row>=menuFirst+8)menuFirst=row-7;
    menuFirst=std::min(menuFirst,maxFirst);
}
bool NavigationUI::handle(const Input& raw,const Input& oldRaw,uint64_t t,float dt){
    inputTime=t;Input n=raw,o=oldRaw;
    if(rocketActive){n.buttons=mapped(raw.buttons);o.buttons=mapped(oldRaw.buttons);return flightInput(n,n.buttons&~o.buttons,dt);}
    if(!updateBootTime)updateBootTime=t;
    if(autoUpdates&&!autoUpdateAttempted&&!addon.busy()&&page==None&&t-updateBootTime>10000000){
        autoUpdateAttempted=true;static const char* languages[]={"en","pt_BR","es","fr","it","de"};autoUpdateJob=addon.start(AddonManager::UpdateCheck,"",languages[std::min(lang,5u)]);
    }
    if(addon.busy()){auto job=addon.job();if(addon.poll()){if(autoUpdateJob){
        if(job==AddonManager::UpdateCheck&&addon.ok()&&addon.updateReady()&&autoUpdates){autoUpdateJob=addon.start(AddonManager::UpdateDownload);if(autoUpdateJob)core.flash(tr("Downloading verified update","Baixando atualização verificada"));}
        else{autoUpdateJob=false;if(job==AddonManager::UpdateDownload&&addon.ok())core.flash(tr("Update saved; install using VitaShell","Atualização salva; instale pelo VitaShell"));}
    }else if(job>=AddonManager::Wiki){if(!addon.ok())addonStatus=addon.error();if(job==AddonManager::Trajectories&&addon.ok()){open(AddonRestart);row=1;}else{open(OnlineContent);if(job==AddonManager::Wiki&&addon.ok())menuPhoto(addon.photo());}}else if(addon.ok()){if(job==AddonManager::Catalog)open(AddonStore);else if(job==AddonManager::Metadata)open(AddonDetail);else if(job==AddonManager::InstallFlightModel){rocketDownload=false;open(RocketSelect);row=hangarProfile;}else{open(AddonRestart);row=1;}}else{addonStatus=addon.error();if(rocketDownload){rocketDownload=false;open(RocketSelect);row=hangarProfile;core.flash(addonStatus);}else open(AddonStore);}}}
    if(imeActive){pollSearch();return true;}
    if(page==Capture){const uint32_t p=raw.buttons&~oldRaw.buttons;if(p&Start){open(Remap);return true;}for(unsigned i=0;i<11;++i)if(p&bindings[i]){std::swap(bindings[i],bindings[remapIndex]);savePrefs();open(Remap);row=remapIndex;return true;}return true;}
    if(page==None){n.buttons=mapped(raw.buttons);o.buttons=mapped(oldRaw.buttons);}
    const uint32_t pressed=n.buttons&~o.buttons;
    if(page!=None){
        if(page==RocketSelect&&(pressed&Square)){
            hangarProfile=row;auto s=hangar::ship(row);
            if(!*s.id){core.flash(tr("No verified add-on for this vehicle","Sem complemento verificado para esta nave"));return true;}
            if(addon.flightInstalled(s.id)){core.flash(tr("Add-on already installed","Complemento já instalado"));return true;}
            rocketDownload=true;startAddonJob(AddonManager::Metadata,s.id);return true;
        }
        if(pressed&Start){if(page==AddonTransfer){addon.cancel();return true;}close();return true;}
        if(pressed&Circle){back();return true;}
        if(page==Overlay){
            if(pressed&Up)row=(row+4)%5;
            if(pressed&Down)row=(row+1)%5;
            if(pressed&Cross){activate();return true;}
            const float step=std::max(0.0f,std::min(dt,0.1f))*30.0f;
            const float sx=invX?-1.0f:1.0f,sy=invY?-1.0f:1.0f;
            if(n.lx||n.ly)moveView(n.lx*9*step*sensitivity*sx,n.ly*9*step*sensitivity*sy);
            if(n.rx)core.mouseMove(n.rx*9*step*sensitivity*sx,0,CelestiaCore::LeftButton);
            if(n.ry)zoom(n.ry*0.08f*step*sy);
            if(n.fingers==1&&o.fingers==0){menuTouch=n.x>=886&&n.x<948&&n.y>=107&&n.y<437;menuTouchId=n.id;menuStartX=n.x;menuStartY=n.y;}
            else if(n.fingers==0&&o.fingers==1){if(menuTouch&&o.id==menuTouchId&&o.x>=886&&o.x<948&&o.y>=107&&o.y<437&&distance(o.x,o.y,menuStartX,menuStartY)<12){row=std::min(4u,unsigned((o.y-107)/66));menuTouch=false;activate();}else menuTouch=false;}
            else if(n.fingers==1&&o.fingers==1&&n.id==o.id&&!menuTouch)moveView((n.x-o.x)*touchSensitivity,(n.y-o.y)*touchSensitivity);
            else if(n.fingers==2){menuTouch=false;if(o.fingers==2){float a=distance(n.x,n.y,n.x2,n.y2),b=distance(o.x,o.y,o.x2,o.y2);if(a>8&&b>8)pinchView(std::log(b/a));}}
            return true;
        }
        if(page==AddonRestart){
            if(pressed&(Left|Right|Up|Down))row=1-row;
            if(pressed&Cross){activate();return true;}
            if(n.fingers==1&&o.fingers==0){menuTouch=true;menuTouchId=n.id;menuStartX=n.x;menuStartY=n.y;}
            else if(n.fingers==0&&o.fingers==1&&menuTouch&&o.id==menuTouchId){menuTouch=false;if(distance(o.x,o.y,menuStartX,menuStartY)<12&&o.y>=298&&o.y<=352&&((o.x>=145&&o.x<=465)||(o.x>=495&&o.x<=815))){row=o.x>=495;activate();}}
            else if(n.fingers>1)menuTouch=false;
            return true;
        }
        if(page==Info){
            if(pressed&Left&&row%2) --row;
            if(pressed&Right&&row%2==0&&row<12)++row;
            if(pressed&Up&&row>=2)row-=2;
            if(pressed&Down&&row+2<13)row+=2;
            if(pressed&Cross){activate();return true;}
            if(n.fingers==1&&o.fingers==0){menuTouch=true;menuTouchId=n.id;menuStartX=n.x;menuStartY=n.y;}
            else if(n.fingers==0&&o.fingers==1&&menuTouch&&o.id==menuTouchId){menuTouch=false;if(distance(o.x,o.y,menuStartX,menuStartY)<12&&o.x>=144&&o.x<816&&o.y>=153&&o.y<496){unsigned i=unsigned((o.y-153)/49)*2+(o.x>=480);if(i<13){row=i;activate();}}}
            else if(n.fingers>1)menuTouch=false;
            return true;
        }
        std::vector<std::string> local;const auto& v=page==Objects?objects():(local=rows());
        if(!v.empty()){
            if(pressed&Up)row=(row+v.size()-1)%v.size();
            if(pressed&Down)row=(row+1)%v.size();
            if(pressed&L)row=row>8?row-8:0;
            if(pressed&R)row=std::min<unsigned>(row+8,v.size()-1);
            if(pressed&(Up|Down|L|R))keepRowVisible(v.size());
        }
        if(page==Search){
            if(pressed&Left)letter=(letter+sizeof(alphabet)-2)%(sizeof(alphabet)-1);
            if(pressed&Right)letter=(letter+1)%(sizeof(alphabet)-1);
            if(pressed&Square&&!query.empty())query.pop_back();
            if(pressed&Triangle){search();return true;}
        }
        if(pressed&Cross){menuTouch=false;activate();return true;}
        const unsigned maxFirst=v.size()>8?unsigned(v.size()-8):0;
        const float hitLeft=page==Sidebar?550.0f:92.0f, hitRight=page==Sidebar?960.0f:868.0f, scrollX=page==Sidebar?938.0f:844.0f;
        if(n.fingers==1&&o.fingers==0&&n.x>=hitLeft&&n.x<=hitRight&&n.y>=120&&n.y<456){
            menuTouch=true;menuDrag=false;menuTouchId=n.id;menuStartX=n.x;menuStartY=n.y;menuCarry=0;
            if(n.x>=scrollX&&maxFirst){menuDrag=true;menuFirst=unsigned(std::round(std::max(0.0f,std::min(1.0f,(n.y-120)/336.0f))*maxFirst));row=menuFirst;}
        }else if(menuTouch&&n.fingers==1&&o.fingers==1&&n.id==menuTouchId&&o.id==menuTouchId){
            if(distance(n.x,n.y,menuStartX,menuStartY)>9)menuDrag=true;
            if(menuDrag&&maxFirst){
                if(menuStartX>=scrollX)menuFirst=unsigned(std::round(std::max(0.0f,std::min(1.0f,(n.y-120)/336.0f))*maxFirst));
                else{
                    menuCarry+=o.y-n.y;
                    const int delta=int(menuCarry/30.0f);
                    if(delta){menuFirst=unsigned(std::max(0,std::min(int(maxFirst),int(menuFirst)+delta)));menuCarry-=delta*30.0f;}
                }
                if(row<menuFirst||row>=menuFirst+8)row=menuFirst;
            }
        }else if(menuTouch&&n.fingers==0){
            const bool tap=!menuDrag&&o.fingers==1&&o.id==menuTouchId&&o.x>=hitLeft&&o.x<scrollX&&o.y>=120&&o.y<456;
            menuTouch=false;menuDrag=false;
            if(tap){const unsigned choice=menuFirst+unsigned((o.y-120)/42);if(choice<v.size()){row=choice;activate();}}
        }else if(n.fingers>1){menuTouch=false;menuDrag=false;}
        return true;
    }
    if(pressed&Start){open(Overlay);return true;}
    auto& sim=*core.getSimulation();
    if(pressed&Select)selectChord=false;
    if((n.buttons&Select)&&(n.buttons&Down)&&!selectChord){selectChord=true;sim.setPauseState(!sim.getPauseState());}
    if(!(n.buttons&Select)&&(o.buttons&Select)&&!selectChord){catalogBack=None;open(Catalog);return true;}
    if(n.buttons&Select){}
    else{
        if(pressed&Up)core.charEntered('l');
        if(pressed&Down)core.charEntered('k');
        if(pressed&Left)core.charEntered('j');
        if(pressed&Right){sim.setTimeScale(1.0);sim.setPauseState(false);}
    }
    if(pressed&L)cycle(-1);if(pressed&R)cycle(1);
    if(pressed&Cross)go();
    if(pressed&Circle){core.cancelScript();sim.cancelMotion();sim.setTargetSpeed(0);}
    if(pressed&Square&&!sim.getSelection().empty())sim.centerSelection();
    if(pressed&Triangle){triangleStart=t;triangleLong=false;}
    if((n.buttons&Triangle)&&triangleStart&&!triangleLong&&t-triangleStart>=650000){surface();triangleLong=true;}
    if(!(n.buttons&Triangle)&&(o.buttons&Triangle)){
        if(triangleStart&&!triangleLong&&!sim.getSelection().empty())track();
        triangleStart=0;
    }
    const float step=std::max(0.0f,std::min(dt,0.1f))*30.0f;
    const float sx=invX?-1.0f:1.0f,sy=invY?-1.0f:1.0f;
    if(n.lx||n.ly)moveView(n.lx*9*step*sensitivity*sx,n.ly*9*step*sensitivity*sy);
    if(n.rx)core.mouseMove(n.rx*9*step*sensitivity*sx,0,CelestiaCore::LeftButton);
    if(n.ry)zoom(n.ry*0.08f*step*sy);
    if(n.fingers==2){
        touchPinched=true;
        if(o.fingers==2){
            float a=distance(n.x,n.y,n.x2,n.y2),b=distance(o.x,o.y,o.x2,o.y2);
            if(a>8&&b>8)pinchView(std::log(b/a));
        }
    }else if(n.fingers==1){
        if(o.fingers==0){touchStartX=n.x;touchStartY=n.y;touchMoved=false;touchPinched=false;}
        else if(o.fingers==1&&n.id==o.id){
            if(distance(n.x,n.y,touchStartX,touchStartY)>6)touchMoved=true;
            if(touchMoved&&!touchPinched)moveView((n.x-o.x)*touchSensitivity,(n.y-o.y)*touchSensitivity);
        }else touchPinched=true;
    }else if(o.fingers==1&&!touchMoved&&!touchPinched){
        const bool dbl=tapTime&&t-tapTime<350000&&distance(o.x,o.y,tapX,tapY)<28;
        core.mouseButtonDown(o.x,o.y,CelestiaCore::LeftButton);
        core.mouseButtonUp(o.x,o.y,CelestiaCore::LeftButton);
        if(dbl){go();tapTime=0;}else{tapTime=t;tapX=o.x;tapY=o.y;}
    }
    return false;
}

// Rocket flight is opt-in; the original observer remains unchanged outside it.
namespace {
struct RocketBody {const char* name;double mu,density,scale;bool solid;};
const RocketBody flightBodies[]={
 {"Sol/Earth",398600.4418,1.225,8.5,true},
 {"Sol/Earth/Moon",4902.8,0,1,true},
 {"Sol/Mars",42828.37,.020,11.1,true},
 {"Sol/Mercury",22031.87,0,1,true},
 {"Sol/Venus",324858.6,65,15.9,true},
 {"Sol/Jupiter",126686534,0,1,false},
 {"Sol/Saturn",37931187,0,1,false},
 {"Sol/Uranus",5793939,0,1,false},
 {"Sol/Neptune",6836529,0,1,false},
 {"Sol/Pluto",869.6,0,1,true},
 {"Sol",132712440018.0,0,1,false},
 {"Proxima Centauri",1.63e10,0,1,false},
 {"Sirius",2.75e11,0,1,false}
};
const unsigned flightCount=sizeof(flightBodies)/sizeof(flightBodies[0]);
const double kmPerMicroLy=9460730.4725808;
flight::V fv(const Vec3d& v){return flight::V(v.x,v.y,v.z);}
Vec3d cv(flight::V v){return Vec3d(v.x,v.y,v.z);}
}
void NavigationUI::sampleFlight(double jd){
    for(unsigned i=0;i<flightCount;++i){
        auto& b=rocketSamples[i];b=flight::BodySample();
        const Selection& s=rocketBodies[i];if(s.empty())continue;
        b.radius=s.radius();if(!(b.radius>0)||!std::isfinite(b.radius))continue;
        auto a=s.getPosition(jd),next=s.getPosition(jd+1.0/86400.0);
        b.center=fv(a-rocketOrigin)*kmPerMicroLy;
        b.velocity=fv(next-a)*kmPerMicroLy;
        b.mu=flightBodies[i].mu;b.density=flightBodies[i].density;b.scale=flightBodies[i].scale;
        b.solid=flightBodies[i].solid;b.valid=std::isfinite(b.center.norm())&&std::isfinite(b.velocity.norm());
    }
}
void NavigationUI::startFlight(unsigned which){
    auto& sim=*core.getSimulation();rocketBodies.clear();
    for(const auto& b:flightBodies)rocketBodies.push_back(resolve(b.name));
    if(rocketBodies[0].empty()||rocketBodies[10].empty()){core.flash(tr("Flight catalog unavailable","Catalogo de voo indisponivel"));return;}
    unsigned home=0;for(unsigned i=0;i<flightCount;++i)if(!rocketBodies[i].empty()&&rocketBodies[i]==sim.getSelection())home=i;
    if(!flightBodies[home].solid)home=0;
    rocketOrigin=rocketBodies[10].getPosition(sim.getTime());sampleFlight(sim.getTime());
    if(!rocketSamples[home].valid)return;
    const auto& b=rocketSamples[home];
    flight::V normal=(fv(sim.getObserver().getPosition()-rocketOrigin)*kmPerMicroLy-b.center).unit();
    if(normal.norm()<.5)normal=flight::V(0,1,0);
    rocket=flight::State();rocket.normal=normal;rocket.pos=b.center+normal*(b.radius+.02);
    rocket.vel=b.velocity;rocket.contact=home;rocket.status=flight::Landed;
    rocketProfile=std::min(which,hangar::count()-1);rocketThird=false;clearRocketModel();rocketTarget=home==0?1:0;rocketInput=Input{};
    rocketOldPause=savedPause;rocketOldScale=sim.getTimeScale();
    core.cancelScript();sim.cancelMotion();sim.setTrackedObject(Selection());sim.setTargetSpeed(0);
    sim.setFrame(ObserverFrame::Universal,Selection());
    sim.getActiveObserver()->setVelocity(Vec3d(0,0,0));
    sim.setSelection(rocketBodies[home]);close();sim.setPauseState(false);sim.setTimeScale(1);
    sim.setObserverPosition(rocketOrigin+cv(rocket.pos)*(1.0/kmPerMicroLy));
    rocketActive=true;loadRocketFallback(rocketProfile);rocketThird=rocketModelReady();log(("ROCKET enter approximation=1 profile="+std::to_string(rocketProfile)+" model="+std::to_string(rocketThird)).c_str());
}
void NavigationUI::endFlight(){
    auto& sim=*core.getSimulation();rocketActive=false;rocketThird=false;clearRocketModel();sim.setTargetSpeed(0);sim.getActiveObserver()->setVelocity(Vec3d(0,0,0));
    sim.setPauseState(rocketOldPause);sim.setTimeScale(rocketOldScale);core.vitaResetClock();log("ROCKET exit");
}
bool NavigationUI::flightInput(const Input& n,uint32_t pressed,float dt){
    if(pressed&(Circle|Start)){endFlight();if(pressed&Start)open(Overlay);return true;}
    if(pressed&Select){if(rocketModelReady())rocketThird=!rocketThird;else core.flash(tr("No flight model loaded","Nenhum modelo de voo carregado"));}
    rocketInput=n;float step=std::max(0.0f,std::min(dt,.1f))*30;
    if(n.lx||n.ly)core.mouseMove(n.lx*9*step,n.ly*9*step,CelestiaCore::LeftButton);
    if(n.ry)zoom(n.ry*.08f*step);
    if(pressed&(Cross|Up|Down|Square|Triangle))log(("ROCKET input="+std::to_string(pressed)+" status="+std::to_string(int(rocket.status))).c_str());
    const double inputSeconds=std::max(0.0,std::min(double(dt),.1));
    if(n.buttons&L)rocket.throttle=std::max(0.0,rocket.throttle-inputSeconds*.5);
    if(n.buttons&R)rocket.throttle=std::min(1.0,rocket.throttle+inputSeconds*.5);
    if(pressed&(Left|Right)){
        for(unsigned i=0;i<flightCount;++i){rocketTarget=(rocketTarget+flightCount+(pressed&Right?1:-1))%flightCount;
            if(rocketSamples[rocketTarget].valid)break;}
    }
    if(pressed&Triangle){
        if(flight::profile(rocketProfile).warpC<=0)core.flash(tr("Hyperdrive is fiction only","Hipervelocidade apenas na ficcao"));
        else if(rocket.status==flight::Warp){rocket.status=flight::Flying;rocket.vel=flight::V();}
        else if(rocket.status!=flight::Crashed){rocket.status=flight::Warp;log("ROCKET warp fiction");}
    }
    return true;
}
void NavigationUI::advanceFlight(float rawDt){
    if(!rocketActive)return;
    auto& sim=*core.getSimulation();
    double dt=std::max(0.0,std::min(double(rawDt),.10));if(dt<=0)return;
    sampleFlight(sim.getTime());
    const auto p=flight::profile(rocketProfile);
    auto prev=rocket.status;
    if(rocket.status==flight::Warp){
        flight::warpStep(rocket,p,rocketSamples[rocketTarget],dt);
    }else{
        // Ephemerides sampled once per frame. Interpolate their linear motion
        // during a bounded set of substeps, retaining deterministic CPU physics.
        unsigned n=std::max(1u,unsigned(std::ceil(dt*120)));double h=dt/n;
        for(unsigned i=0;i<flightCount;++i)if(rocketSamples[i].valid)rocketSamples[i].center=rocketSamples[i].center-rocketSamples[i].velocity*dt;
        for(unsigned k=0;k<n;++k){
            unsigned near=flight::nearest(rocket,rocketSamples,flightCount);
            flight::V dir;
            if(rocketInput.buttons&Cross)dir=fv(Vec3d(0,0,-1)*sim.getObserver().getOrientation().toMatrix3()).unit();
            if(near<flightCount){
                const auto& b=rocketSamples[near];
                if(rocketInput.buttons&Up)dir=(rocket.pos-b.center).unit();
                if(rocketInput.buttons&Down)dir=(b.center-rocket.pos).unit();
                if(rocketInput.buttons&Square)dir=(b.velocity-rocket.vel).unit();
            }
            flight::step(rocket,p,rocketSamples,flightCount,dir,h);
            for(unsigned i=0;i<flightCount;++i)if(rocketSamples[i].valid)rocketSamples[i].center=rocketSamples[i].center+rocketSamples[i].velocity*h;
        }
    }
    if(!std::isfinite(rocket.pos.norm())||!std::isfinite(rocket.vel.norm())){endFlight();log("ROCKET invalid state stopped");return;}
    sim.setObserverPosition(rocketOrigin+cv(rocket.pos)*(1.0/kmPerMicroLy));
    sim.getActiveObserver()->setVelocity(Vec3d(0,0,0));
    if(prev!=rocket.status)log(rocket.status==flight::Landed?"ROCKET landed":rocket.status==flight::Crashed?"ROCKET collision":"ROCKET flight");
}
void NavigationUI::drawFlight(){
    if(!rocketActive)return;
    if(rocketThird)drawRocketModel();
    unsigned near=flight::nearest(rocket,rocketSamples,flightCount);
    double alt=0,speed=rocket.vel.norm();
    if(near<flightCount){const auto& b=rocketSamples[near];alt=(rocket.pos-b.center).norm()-b.radius;speed=(rocket.vel-b.velocity).norm();}
    char a[128],b[128],c[128];
    const auto p=flight::profile(rocketProfile);
    const char* status=rocket.status==flight::Landed?"LANDED":rocket.status==flight::Crashed?"CRASHED":rocket.status==flight::Warp?"HYPERDRIVE":"FLIGHT";
    std::snprintf(a,sizeof(a),"%s | %s | %.3f km/s",p.name,status,speed);
    std::snprintf(b,sizeof(b),"ALT %.3f km | THR %.0f%% | FUEL %.0f%%",alt,rocket.throttle*100,p.warpC>0?100:std::max(0.0,(rocket.mass-p.dryFraction)/(1-p.dryFraction))*100);
    std::snprintf(c,sizeof(c),"DEST %s | %s",flightBodies[rocketTarget].name,p.warpC>0?"FICTION":"REALISTIC APPROX.");
    menuDraw("",{a,b,c},0,"X thrust | UP lift | SQ brake | SELECT view | TRI warp | O exit",0,7);
}

void NavigationUI::draw(){
    if(page==None)return;
    std::vector<std::string> local;const auto& v=page==Objects?objects():(local=rows());
    if(!v.empty()){row=std::min<unsigned>(row,v.size()-1);if(page!=Overlay&&page!=Info)keepRowVisible(v.size());}
    std::string detail;
    if(page==Overlay&&inputTime<modeToastUntil)detail=objectMode?tr("Switched to object mode","Alternado para modo de objeto"):tr("Switched to camera mode","Alternado para modo de câmera");
    if(page==Info){auto s=core.getSimulation()->getSelection();if(!s.empty()){char b[96];std::snprintf(b,sizeof(b),"%s %.3f km",tr("Radius:","Raio:").c_str(),s.radius());detail=b;if(auto* body=s.body()){const auto* rotation=body->getRotationModel(core.getSimulation()->getTime());if(rotation&&rotation->isPeriodic()){char r[48];std::snprintf(r,sizeof(r)," | %s %.2f h",tr("Rotation:","Rotação:").c_str(),rotation->getPeriod()*24);detail+=r;}if(body->getAtmosphere())detail+=" | "+tr("Atmosphere","Atmosfera");}}}
    if(page==AddonTransfer){unsigned total=addon.total();detail=total?std::to_string(std::min(100u,unsigned(100.0*addon.received()/total)))+"%":"...";}
    menuDraw(title(),v,row,footer(),menuFirst,page==Overlay?1:page==Sidebar?2:page==Info?3:page==AddonRestart?4:page==AddonTransfer?5:page==OnlineContent&&lastOnline==AddonManager::Wiki&&!addon.photo().empty()?6:0,objectMode,detail);
}
void NavigationUI::labOverlayPage(unsigned which){if(page!=None)close();modeToastUntil=0;if(which==0){setObjectMode(true);open(Overlay);}else if(which==1){setObjectMode(false);open(Overlay);}else if(which==2)open(Sidebar);else if(which==3)open(Info);}
bool NavigationUI::labSelect(const char* name,bool follow){
    open(Catalog);
    Selection expected=resolve(name);
    if(expected.empty()){close();return false;}
    choose(name);
    if(core.getSimulation()->getSelection()!=expected)return false;
    Input a{},b{};a.buttons=follow?Triangle:Cross;
    handle(a,b,2000000,0.033f);
    if(follow){handle(b,a,2100000,0.033f);if(core.getSimulation()->getTrackedObject()!=expected)return false;}
    return true;
}
bool NavigationUI::selfTest(){
    const double t=core.getSimulation()->getTime();
    const bool before=core.getSimulation()->getPauseState();
    Input a{},b{};a.buttons=Start;
    handle(a,b,1000000,0.033f);
    if(!paused()||!core.getSimulation()->getPauseState()||core.getSimulation()->getTime()!=t)return false;
    if(page!=Overlay||row!=4)return false;
    draw();
    a.buttons=Cross;handle(a,b,1100000,0.033f);
    if(paused()||core.getSimulation()->getPauseState()!=before)return false;
    log("LAB PASS pause menu state");
    open(Overlay);row=0;activate();if(!paused()||objectMode)return false;
    row=0;activate();if(!paused()||!objectMode)return false;
    close();log("LAB PASS camera/object mode switch");
    const float old=core.getSimulation()->getActiveObserver()->getFOV();
    a.buttons=0;a.ry=-1;handle(a,b,1200000,0.033f);
    if(core.getSimulation()->getActiveObserver()->getFOV()>=old)return false;
    core.getSimulation()->getActiveObserver()->setFOV(old);core.setZoomFromFOV();
    log("LAB PASS right stick zoom");
    auto& sim=*core.getSimulation();sim.setTime(t-100.0);sim.setTimeScale(1000.0);
    open(Pause);row=3;activate();
    if(paused()||sim.getPauseState()||sim.getTimeScale()!=1.0||std::abs(sim.getTime()-currentTdb())>2.0/86400.0)return false;
    log("LAB PASS real time synchronization");
    open(Logs);
    if(logLines.size()<8||logLines[0]!="B29: gravacao confirmada"){
        log(("LAB FAIL current session log viewer lines="+std::to_string(logLines.size())+
             " header="+(logLines.empty()?std::string("(empty)"):logLines[0])).c_str());
        return false;
    }
    draw();close();log("LAB PASS current session log viewer");
    open(Catalog); Input down{},move{},up{};down.fingers=1;down.id=7;down.x=400;down.y=380;move=down;move.y=180;
    handle(down,up,3000000,0.033f);handle(move,down,3100000,0.033f);handle(up,move,3200000,0.033f);
    if(page!=Catalog||menuFirst==0){log("LAB FAIL menu drag");return false;}
    close();log("LAB PASS menu drag no accidental selection");
    // Exercise the actual flight-menu integration on the emulator, not just the pure solver.
    const Selection beforeFlight=sim.getSelection();const UniversalCoord beforePosition=sim.getObserver().getPosition();
    const bool beforePause=sim.getPauseState();const double beforeScale=sim.getTimeScale();
    sim.setSelection(resolve("Sol/Earth"));open(Sidebar);row=19;activate();
    if(page!=RocketSelect){log("LAB FAIL rocket menu");return false;}
    row=4;activate();
    if(!rocketActive||!rocketThird||!rocketModelReady()||rocket.status!=flight::Landed||!rocketSamples[1].valid){log("LAB FAIL rocket start");return false;}
    advanceFlight(.033f);core.draw();drawFlight();
    Input warp{},neutral{};warp.buttons=Triangle;handle(warp,neutral,3300000,.033f);advanceFlight(.033f);
    if(rocket.status!=flight::Flying||!std::isfinite(rocket.pos.norm())){log("LAB FAIL rocket warp");return false;}
    core.draw();drawFlight();
    Input leave{};leave.buttons=Circle;handle(leave,neutral,3400000,.033f);
    if(rocketActive||paused()||sim.getPauseState()!=beforePause||sim.getTimeScale()!=beforeScale){log("LAB FAIL rocket exit");return false;}
    sim.setSelection(beforeFlight);sim.setObserverPosition(beforePosition);core.vitaResetClock();
    log("LAB PASS rocket menu land warp exit");
    return true;
}
}
