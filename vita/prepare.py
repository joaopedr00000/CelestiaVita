#!/usr/bin/env python3
"""Prepare the pinned upstream source for the native Vita build.
Never modifies the original fork's desktop sources.
"""
import pathlib, re, sys, subprocess
root = pathlib.Path(sys.argv[1]).resolve()
out = pathlib.Path(sys.argv[2]).resolve()
out.mkdir(parents=True, exist_ok=True)
if 'AC_INIT([celestia], [1.6.4]' not in (root/'configure.ac').read_text():
    raise SystemExit('Expected Celestia 1.6.4')
if not (root/"content-manifest.json").exists():
    subprocess.run([sys.executable, str(pathlib.Path(__file__).with_name("update_planets.py")), str(root)], check=True)
glext = root/'src/celengine/glext.cpp'
s = glext.read_text()
if 'CELESTIA_VITA' not in s:
    s = s.replace('#ifndef _WIN32\n// Assume', '#if !defined(_WIN32) && !defined(CELESTIA_VITA)\n// Assume', 1)
    anchor = '#if defined(QT_OPENGL_LIB) && defined(_WIN32) && !defined(_MSC_VER)'
    assert anchor in s
    s = s.replace(anchor, '''#if defined(CELESTIA_VITA)
extern "C" void* vglGetProcAddress(const char*);
#define GET_GL_PROC_ADDRESS(name) vglGetProcAddress(name)
#elif defined(QT_OPENGL_LIB) && defined(_WIN32) && !defined(_MSC_VER)''',1)
    glext.write_text(s)
# Vita newlib does not expose BSD tm_gmtoff/tm_zone fields.
# Use the upstream portable date formatter and explicitly use UTC on Vita.
astro = root/'src/celengine/astro.cpp'
s = astro.read_text()
guard = '#if defined(__GNUC__) && !defined(_WIN32)'
if guard + ' && !defined(CELESTIA_VITA)' not in s:
    s = s.replace(guard, guard + ' && !defined(CELESTIA_VITA)')
month_guard = '#if !defined(__GNUC__) || defined(_WIN32)'
if month_guard + ' || defined(CELESTIA_VITA)' not in s:
    s = s.replace(month_guard, month_guard + ' || defined(CELESTIA_VITA)')
anchor = 'astro::TDBtoLocal(double tdb)\n{'
if anchor not in s:
    raise SystemExit('Expected TDBtoLocal implementation')
if 'return astro::TDBtoUTC(tdb); // Vita UTC' not in s:
    s = s.replace(anchor, anchor + '\n#ifdef CELESTIA_VITA\n    return astro::TDBtoUTC(tdb); // Vita UTC\n#endif', 1)
astro.write_text(s)
# Vita filesystem: no POSIX account database or shell word expansion.
# Preserve literal paths including spaces; expand only the local data home.
directory = root/'src/celutil/unixdirectory.cpp'
s = directory.read_text()
if 'CELESTIA_VITA filesystem' not in s:
    start = s.index('std::string WordExp(')
    end = s.index('bool MkDir(', start)
    s = s[:start] + '''// CELESTIA_VITA filesystem
std::string WordExp(const std::string& filename)
{
    if (filename == "~") return "ux0:data/CelestiaVita";
    if (filename.compare(0, 2, "~/") == 0)
        return "ux0:data/CelestiaVita/" + filename.substr(2);
    return filename;
}
string HomeDir() { return "ux0:data/CelestiaVita"; }
bool IsAbsolutePath(const std::string& p)
{
    return !p.empty() && (p[0] == '/' || p.find(':') != std::string::npos);
}
string WriteableDataPath() { return "ux0:data/CelestiaVita"; }

''' + s[end:]
    s = s.replace('    stat(filename.c_str(), &buf);\n    return S_ISDIR(buf.st_mode);', '    return stat(filename.c_str(), &buf) == 0 && S_ISDIR(buf.st_mode);')
    directory.write_text(s)

# Unsupported fixed-function features must not be advertised as working.
# This intermediate renderer keeps basic geometry, textures and lighting;
# texture generation / shadow passes need a later native implementation.
context = root/'src/celengine/glcontext.cpp'
s = context.read_text()
anchor = 'bool GLContext::renderPathSupported(GLRenderPath path) const\n{'
if 'CELESTIA_VITA render path' not in s:
    assert anchor in s
    s = s.replace(anchor, anchor + '\n    // CELESTIA_VITA render path\n    return path == GLPath_Basic;', 1)
    context.write_text(s)
render = root/'src/celengine/render.cpp'
s = render.read_text()
if 'CELESTIA_VITA shadow gate' not in s:
    s = s.replace('renderFlags = _renderFlags;', 'renderFlags = _renderFlags & ~(ShowEclipseShadows | ShowRingShadows | ShowCloudShadows); // CELESTIA_VITA shadow gate', 1)
    anchor = '    float inner = rings.innerRadius / planetRadius;'
    assert anchor in s
    s = s.replace(anchor, '    renderShadow = false; // unsupported texture coordinate generation\n' + anchor, 1)
    # Only these calls are missing. The associated unsupported rendering
    # paths are disabled above; do not provide fake OpenGL entry points.
    s = re.sub(r'^([ \t]*)(glTexGeni|glTexGenfv|glLightModeli|glTexParameterfv)\([^\n]*\);[ \t]*$', r'\1/* Vita: unavailable legacy operation, feature disabled. */', s, flags=re.M)
    render.write_text(s)
for relative in ('src/celengine/renderglsl.cpp','src/celengine/texture.cpp'):
    file = root/relative
    s = file.read_text()
    if relative.endswith('texture.cpp') and 'Vita: no texture query' not in s:
        anchor = 'static bool testMaxLevel()\n{'
        start = s.index(anchor)
        end = s.index('\n}', start)+2
        s = s[:start] + anchor + '\n    return false; // Vita: no texture query\n}' + s[end:]
    s = re.sub(r'^([ \t]*)glTexParameterfv\([^\n]*\);[ \t]*$', r'\1/* Vita: custom texture border color unavailable. */', s, flags=re.M)
    file.write_text(s)


# Modern catalogs can specify orbital periods in explicit time units.
# Their converted VitaPeriodDays values must not be interpreted as years
# when the orbit is around a star.
obj = root/'src/celengine/parseobject.cpp'
s = obj.read_text()
if 'VitaPeriodDays' not in s:
    anchor = 'if (!orbitData->getNumber("Period", period))'
    assert anchor in s
    s = s.replace(anchor, 'const bool vitaPeriodDays = orbitData->getNumber("VitaPeriodDays", period);\n    if (!vitaPeriodDays && !orbitData->getNumber("Period", period))', 1)
    anchor = 'period = period * 365.25;'
    assert anchor in s
    s = s.replace(anchor, 'if (!vitaPeriodDays) period = period * 365.25;', 1)
    obj.write_text(s)

# Keep all Gaia records but avoid duplicate catalog indexes at peak load.
# The binary catalog is sorted by ID by the host-side importer. Check this
# at runtime too; older unsorted datasets still use the upstream index.
db = root/'src/celengine/stardb.cpp'
s = db.read_text()
if 'Vita: sorted binary catalog' not in s:
    s = '#include <cstdio>\nnamespace vita { void log(const char*); }\n' + s
    anchor = 'unsigned int totalStars = nStars + nStarsInFile;'
    assert anchor in s
    s = s.replace(anchor, anchor + '''
    bool vitaSorted = (nStars == 0);
    uint32 vitaLast = 0;
    char vitaMessage[128];
    std::snprintf(vitaMessage, sizeof(vitaMessage), "STARDB loading %u records, Star=%u bytes", (unsigned)nStarsInFile, (unsigned)sizeof(Star));
    vita::log(vitaMessage);
''',1)
    anchor = 'unsortedStars.add(star);'
    assert anchor in s
    s = s.replace(anchor, '''
        if (nStars > 0 && catNo < vitaLast) vitaSorted = false;
        vitaLast = catNo;
        unsortedStars.add(star);
        if ((nStars + 1) % 250000 == 0)
        {
            std::snprintf(vitaMessage, sizeof(vitaMessage), "STARDB loaded %u records", (unsigned)(nStars+1));
            vita::log(vitaMessage);
        }''',1)
    anchor = 'binFileStarCount = unsortedStars.size();'
    assert anchor in s
    s = s.replace(anchor, anchor + '''
        vita::log("STARDB records complete, preparing loading index");
        if (vitaSorted)
        {
            vita::log("STARDB Vita: sorted binary catalog; no temporary pointer index");
            return true;
        }
''',1)
    anchor = '    // Next check for stars loaded from an stc file'
    assert anchor in s
    s = s.replace(anchor, '''
    if (binFileCatalogNumberIndex == NULL && binFileStarCount != 0)
    {
        unsigned int lo = 0, hi = binFileStarCount;
        while (lo < hi)
        {
            unsigned int mid = lo + (hi-lo)/2;
            if (unsortedStars[mid].getCatalogNumber() < catalogNumber) lo = mid+1;
            else hi = mid;
        }
        if (lo < binFileStarCount && unsortedStars[lo].getCatalogNumber() == catalogNumber)
            return const_cast<Star*>(&unsortedStars[lo]);
    }

''' + anchor,1)
    anchor = '''    buildOctree();
    buildIndexes();

    // Delete the temporary indices used only during loading
    delete binFileCatalogNumberIndex;
    stcFileCatalogNumberIndex.clear();'''
    assert anchor in s
    s = s.replace(anchor, '''    // Free loading indexes before allocating the spatial tree.
    delete[] binFileCatalogNumberIndex;
    binFileCatalogNumberIndex = NULL;
    binFileStarCount = 0;
    stcFileCatalogNumberIndex.clear();
    vita::log("STARDB constructing octree");
    buildOctree();
    vita::log("STARDB constructing final index");
    buildIndexes();
    vita::log("STARDB final index ready");''',1)
    anchor = '    Star* sortedStars    = new Star[nStars];'
    assert anchor in s
    s = s.replace(anchor, '    vita::log("STARDB octree populated; allocating sorted stars");\n' + anchor,1)
    anchor = '    root->rebuildAndSort(octreeRoot, firstStar);'
    assert anchor in s
    s = s.replace(anchor,anchor+'\n    vita::log("STARDB spatial sort complete");',1)
    s = s.replace('namesDB              (NULL),','namesDB              (NULL),\n    catalogNumberIndex   (NULL),',1)
    db.write_text(s)
# Release unused pointer capacity at each split and release each temporary
# node's references as the static tree is built. Never change visibility.
octree = root/'src/celengine/octree.h'
s = octree.read_text()
if 'Vita: reclaim temporary pointers' not in s:
    anchor = '    _objects->resize(nKeptInParent);'
    assert anchor in s
    s = s.replace(anchor, anchor + '\n    if (_objects->capacity() > _objects->size() * 2 + 64)\n        ObjectList(*_objects).swap(*_objects); // Vita: reclaim temporary pointers',1)
    anchor = '    unsigned int nObjects  = (unsigned int) (_sortedObjects - _firstObject);'
    assert anchor in s
    s = s.replace(anchor, '    delete _objects;\n    _objects = NULL;\n' + anchor,1)
    anchor = '            _children[i]->rebuildAndSort(_staticNode->_children[i], _sortedObjects);'
    assert anchor in s
    s = s.replace(anchor, '        {\n'+anchor+'\n            delete _children[i];\n            _children[i] = NULL;\n        }',1)
    octree.write_text(s)

# Fixed low-resolution path and direct native compressed upload. The old
# ARB proc name is not assumed to exist in vitaGL.
texture = root/'src/celengine/texture.cpp'
s=texture.read_text()
if 'Vita direct compressed upload' not in s:
    anchor='using namespace std;'
    assert anchor in s
    s=s.replace(anchor,anchor+'''
// Vita direct compressed upload
extern "C" void glCompressedTexImage2D(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*);
''',1)
    s=s.replace('glx::glCompressedTexImage2DARB(', 'glCompressedTexImage2D(')
    texture.write_text(s)
manager=root/'src/celengine/texmanager.cpp'
s=manager.read_text()
if 'Vita compact texture path' not in s:
    anchor='string TextureInfo::resolve(const string& baseDir)\n{'
    assert anchor in s
    s=s.replace(anchor,anchor+'''
    // Vita compact texture path: fixed low resolution, prefer prepared DDS
    resolution = lores;
    if (source.size() > 4 &&
        (source.substr(source.size()-4)==".jpg" ||
         source.substr(source.size()-4)==".png"))
    {
        const string dds = source.substr(0,source.size()-4)+".dds";
        if (!path.empty())
        {
            const string candidate=path+"/textures"+directories[resolution]+dds;
            ifstream test(candidate.c_str());
            if(test.good())return candidate;
        }
        const string candidate=baseDir+directories[resolution]+dds;
        ifstream test(candidate.c_str());
        if(test.good())return candidate;
    }
''',1)
    anchor='    string pngfile = base + "png";'
    assert anchor in s
    s=s.replace(anchor,'''    {
        string vitaDDS=base+"dds";
        ifstream in(vitaDDS.c_str());
        if(in.good())return vitaDDS;
    }
'''+anchor,1)
    manager.write_text(s)
render=root/'src/celengine/render.cpp'
s=render.read_text()
if 'Vita: locked low resolution' not in s:
    s=s.replace('textureResolution(medres)', 'textureResolution(lores)',1)
    anchor='    if (resolution < TEXTURE_RESOLUTION)\n        textureResolution = resolution;'
    assert anchor in s
    s=s.replace(anchor,'    textureResolution = lores; // Vita: locked low resolution',1)
    render.write_text(s)
# Reclaim manager-owned resources after a grace period, invalidating every
# aliased handle before deletion. Run only after a completed frame and
# GPU synchronization. Disabled by default until repeated-visit testing.
rm=root/'src/celutil/resmanager.h'
s=rm.read_text()
if 'Vita idle cache' not in s:
    anchor='    NameMap loadedResources;'
    assert anchor in s
    s=s.replace(anchor,anchor+'''
    // Vita idle cache: all aliases share one last-use timestamp.
    std::map<std::string,unsigned int> lastUsed;
    unsigned int cacheFrame = 0;
''',1)
    anchor='            if (resources[h].state == ResourceLoaded)\n                return resources[h].resource;'
    assert anchor in s
    s=s.replace(anchor,'''            if (resources[h].state == ResourceLoaded)
            {
                lastUsed[resources[h].resolvedName]=cacheFrame;
                return resources[h].resource;
            }''',1)
    anchor='    const T* getResourceInfo(ResourceHandle h)'
    assert anchor in s
    s=s.replace(anchor,'''
    unsigned int evictIdle(unsigned int frame, unsigned int grace)
    {
        cacheFrame=frame;
        unsigned int removed=0;
        typename NameMap::iterator it=loadedResources.begin();
        while(it!=loadedResources.end())
        {
            if(frame-lastUsed[it->first]<grace){++it;continue;}
            for(typename ResourceTable::iterator r=resources.begin();r!=resources.end();++r)
                if(r->resource==it->second)
                {
                    r->resource=NULL;
                    r->state=ResourceNotLoaded;
                }
            delete it->second;
            lastUsed.erase(it->first);
            it=loadedResources.erase(it);
            ++removed;
        }
        return removed;
    }
    void setCacheFrame(unsigned int frame){cacheFrame=frame;}

'''+anchor,1)
    rm.write_text(s)

# B07: partition actual star records and deeper visible octree branches.
# Keep the original serial traversal as an exact reference and emergency fallback.
f=root/'src/celengine/staroctree.cpp'
s=f.read_text()
if 'Vita parallel ranges' not in s:
    s=s.replace('#include <celengine/staroctree.h>', '''#include <celengine/staroctree.h>
#include <cstdio>
#include <functional>
#include "neon_lab.h"
namespace vita { bool parallelStarJobs(void(*)(void*,unsigned),void*,unsigned,bool(*)(void*,unsigned)); unsigned starJobGranularity(); void log(const char*); }
template<> void StarOctree::processVisibleObjects(StarHandler&, const Point3f&, const Planef*, float, float) const;
namespace {
struct VitaVisibleStar { const Star* star; float distance,mag; };
struct VitaStarCollector : StarHandler {
    std::vector<VitaVisibleStar> hits;
    void process(const Star& s,float d,float m) override { hits.push_back(VitaVisibleStar{&s,d,m}); }
};
struct VitaStarJob {
    const StarOctree* subtree;
    const Star* first;
    unsigned count;
    float scale,dimmest;
};
struct VitaStarQuery {
    Point3f position;
    const Planef* planes;
    float limit;
    std::vector<VitaStarJob> jobs;
    std::vector<VitaStarCollector> result;
    bool reference=false;
    bool cacheValid=false;
    const StarOctree* cachedRoot=nullptr;
    Planef cachedPlanes[5];
    float cachedScale=0;
};
bool vitaStarBounded(void* ctx,unsigned i){
    const auto& job=static_cast<VitaStarQuery*>(ctx)->jobs[i];
    return !job.subtree&&job.count<=128;
}
void vitaStarTask(void* ctx,unsigned i) {
    VitaStarQuery& q=*static_cast<VitaStarQuery*>(ctx);
    const VitaStarJob& job=q.jobs[i];
    VitaStarCollector& out=q.result[i];
    if(job.subtree) {
        job.subtree->processVisibleObjects(out,q.position,q.planes,q.limit,job.scale);
    } else {
        unsigned j=0;
        if(vita::neonDistances()){
            // Gather only groups with four eligible stars. Preserve callback order.
            for(;j+4<=job.count;j+=4){
                bool all=true;
                for(unsigned k=0;k<4;++k)if(!(job.first[j+k].getAbsoluteMagnitude()<job.dimmest))all=false;
                if(all){
                    float x[4],y[4],z[4],d[4];
                    for(unsigned k=0;k<4;++k){const Point3f p=job.first[j+k].getPosition();x[k]=p.x;y[k]=p.y;z[k]=p.z;}
                    vita::distance4(q.position.x,q.position.y,q.position.z,x,y,z,d);
                    for(unsigned k=0;k<4;++k){const Star& obj=job.first[j+k];const float mag=astro::absToAppMag(obj.getAbsoluteMagnitude(),d[k]);if(mag<q.limit||(d[k]<1.0f&&obj.getOrbit()))out.process(obj,d[k],mag);}
                }else for(unsigned k=0;k<4;++k){
                    const Star& obj=job.first[j+k];
                    if(obj.getAbsoluteMagnitude()<job.dimmest){const float d=q.position.distanceTo(obj.getPosition());const float mag=astro::absToAppMag(obj.getAbsoluteMagnitude(),d);if(mag<q.limit||(d<1.0f&&obj.getOrbit()))out.process(obj,d,mag);}
                }
            }
        }
        for(;j<job.count;++j) {
            const Star& obj=job.first[j];
            if(obj.getAbsoluteMagnitude()<job.dimmest) {
                const float distance=q.position.distanceTo(obj.getPosition());
                const float mag=astro::absToAppMag(obj.getAbsoluteMagnitude(),distance);
                if(mag<q.limit||(distance<1.0f&&obj.getOrbit()))out.process(obj,distance,mag);
            }
        }
    }
}
}
''',1)
    anchor='''    // See if this node lies within the view frustum'''
    assert anchor in s
    s=s.replace(anchor,'''    // Vita parallel ranges: split large local arrays and descend through
    // the huge upper levels before dispatch. Preserve DFS callback order.
    static VitaStarQuery q;
    static bool checked=false,compatible=true;
    static unsigned queries=0,cacheHits=0,cacheMisses=0;
    static unsigned cold=0,positionChanged=0,planesChanged=0,limitChanged=0,rootChanged=0;
    if(scale==10000000.0f&&!q.reference&&compatible)
    {
        // Exact key only: never approximate camera, distance or magnitude.
        const bool sameRoot=q.cacheValid&&q.cachedRoot==this&&q.cachedScale==scale;
        const bool samePosition=q.cacheValid&&q.position.x==obsPosition.x&&q.position.y==obsPosition.y&&q.position.z==obsPosition.z;
        const bool sameLimit=q.cacheValid&&q.limit==limitingFactor;
        bool samePlanes=q.cacheValid;
        for(unsigned i=0;samePlanes&&i<5;++i){
            const auto& a=q.cachedPlanes[i];const auto& b=frustumPlanes[i];
            samePlanes=a.normal.x==b.normal.x&&a.normal.y==b.normal.y&&a.normal.z==b.normal.z&&a.d==b.d;
        }
        const bool same=sameRoot&&samePosition&&sameLimit&&samePlanes;
        if(same){
            ++cacheHits;
            for(unsigned i=0;i<q.jobs.size();++i)
                for(const auto& hit:q.result[i].hits)processor.process(*hit.star,hit.distance,hit.mag);
            if(cacheHits==1||cacheHits%120==0){
                char msg[128];std::snprintf(msg,sizeof(msg),"STARCACHE hits=%u misses=%u exact=1",cacheHits,cacheMisses);vita::log(msg);
            }
            return;
        }
        ++cacheMisses;
        if(!q.cacheValid)++cold;
        else{if(!sameRoot)++rootChanged;if(!samePosition)++positionChanged;if(!samePlanes)++planesChanged;if(!sameLimit)++limitChanged;}
        if(cacheMisses==1||cacheMisses%120==0){char msg[200];std::snprintf(msg,sizeof(msg),"STARCACHE_INVALIDATE misses=%u cold=%u root=%u position=%u planes=%u magnitude=%u",cacheMisses,cold,rootChanged,positionChanged,planesChanged,limitChanged);vita::log(msg);}
        q.cacheValid=false;
        q.position=obsPosition;q.planes=frustumPlanes;q.limit=limitingFactor;
        q.jobs.clear();
        const unsigned grain=vita::starJobGranularity();
        const unsigned splitDepth=grain==64?15u:grain==128?14u:13u;
        // Precompute per-plane AABB factors once; no std::function allocation.
        struct Planner {
        VitaStarQuery& q;
        const Point3f& obsPosition;
        const Planef* frustumPlanes;
        float limitingFactor;
        unsigned grain,splitDepth;
        float planeRadius[5];
        void walk(const StarOctree* node,float extent,unsigned depth) {
            for(unsigned i=0;i<5;++i){
                const Planef& plane=frustumPlanes[i];
                float r=extent*planeRadius[i];
                if(plane.normal*Vec3f(node->cellCenterPos.x,node->cellCenterPos.y,node->cellCenterPos.z)-plane.d < -r)return;
            }
            // Beyond the coarse upper levels, dispatch complete branches.
            // Leaf arrays are still split so a dense leaf cannot monopolize one core.
            if(depth>=splitDepth&&node->_children!=NULL&&node->nObjects<=grain){
                q.jobs.push_back(VitaStarJob{node,NULL,0,extent,0});return;
            }
            const float minDistance=(obsPosition-node->cellCenterPos).length()-extent*StarOctree::SQRT3;
            const float dimmest=minDistance>0?astro::appToAbsMag(limitingFactor,minDistance):1000;
            for(unsigned i=0;i<node->nObjects;i+=grain){
                const unsigned count=std::min(grain,node->nObjects-i);
                q.jobs.push_back(VitaStarJob{NULL,node->_firstObject+i,count,extent,dimmest});
            }
            if(node->_children!=NULL&&(minDistance<=0||astro::absToAppMag(node->exclusionFactor,minDistance)<=limitingFactor))
                for(unsigned i=0;i<8;++i)walk(node->_children[i],extent*0.5f,depth+1);
        }
        };
        Planner plan={q,obsPosition,frustumPlanes,limitingFactor,grain,splitDepth,{}};
        for(unsigned i=0;i<5;++i){const auto& n=frustumPlanes[i].normal;plan.planeRadius[i]=abs(n.x)+abs(n.y)+abs(n.z);}
        plan.walk(this,scale,0);
        // Avoid scheduling more work than the query actually contains.
        if(!q.jobs.empty())
        {
            if(q.result.size()<q.jobs.size())q.result.resize(q.jobs.size());
            for(unsigned i=0;i<q.jobs.size();++i)q.result[i].hits.clear();
            // Small/failed dispatch: execute the already planned ranges, not
            // a redundant second octree traversal. Clear partial results first.
            if(!vita::parallelStarJobs(vitaStarTask,&q,(unsigned)q.jobs.size(),vitaStarBounded)){
                for(unsigned i=0;i<q.jobs.size();++i){q.result[i].hits.clear();vitaStarTask(&q,i);}
            }
            {
                ++queries;
                if(!checked)
                {
                    checked=true;
                    VitaStarCollector reference;
                    q.reference=true;
                    processVisibleObjects(reference,obsPosition,frustumPlanes,limitingFactor,scale);
                    q.reference=false;
                    size_t index=0;
                    for(unsigned i=0;i<q.jobs.size()&&compatible;++i)
                        for(const auto& hit:q.result[i].hits){
                            if(index>=reference.hits.size()||hit.star!=reference.hits[index].star||hit.distance!=reference.hits[index].distance||hit.mag!=reference.hits[index].mag){compatible=false;break;}
                            ++index;
                        }
                    compatible=compatible&&index==reference.hits.size();
                    vita::log(compatible?"CPUPOOL serial comparison PASS":"CPUPOOL serial comparison FAIL; serial fallback");
                }
                if(compatible){
                    q.cachedRoot=this;q.cachedScale=scale;
                    for(unsigned i=0;i<5;++i)q.cachedPlanes[i]=frustumPlanes[i];
                    q.cacheValid=true;
                    const bool sample=queries==1||queries%120==0;
                    unsigned hits=0,records=0,branches=0;
                    for(unsigned i=0;i<q.jobs.size();++i){
                        if(sample){records+=q.jobs[i].count;branches+=q.jobs[i].subtree!=NULL;hits+=q.result[i].hits.size();}
                        for(const auto& hit:q.result[i].hits)processor.process(*hit.star,hit.distance,hit.mag);
                    }
                    if(sample){
                        char msg[160];std::snprintf(msg,sizeof(msg),"STARJOBS queries=%u tasks=%u local_records=%u subtrees=%u visible=%u",queries,(unsigned)q.jobs.size(),records,branches,hits);vita::log(msg);
                    }
                    return;
                }
            }
        }
    }

'''+anchor,1)
    f.write_text(s)

# Capture the render stages and depth-partition parameters. Keep the
# original floating-point astronomical positions and clip distances.
render=root/'src/celengine/render.cpp'
s=render.read_text()
if 'Vita B06 render checkpoints' not in s:
    s='#include <cstdio>\n#include <cstring>\n#include <cmath>\n#include <algorithm>\nnamespace vita { void glCheckpoint(const char*); bool traceRender(); void log(const char*); }\n'+s
    anchor='    // Translate the camera before rendering the stars'
    assert anchor in s
    s=s.replace(anchor,'    if(vita::traceRender())vita::glCheckpoint("deep_sky"); // Vita B06 render checkpoints\n'+anchor,1)
    anchor='    glTranslatef(-observerPosLY.x, -observerPosLY.y, -observerPosLY.z);'
    assert anchor in s
    s=s.replace(anchor,'    if(vita::traceRender())vita::glCheckpoint("stars");\n'+anchor,1)
    anchor='''            // Set the depth range for this interval--each interval is allocated an'''
    assert anchor in s
    s=s.replace(anchor,'''            if(vita::traceRender())
            {
                char msg[180];
                std::snprintf(msg,sizeof(msg),"DEPTH interval=%d/%d near=%.9g far=%.9g objects=%u",interval,nIntervals,(double)nearPlaneDistance,(double)farPlaneDistance,(unsigned)renderList.size());
                vita::log(msg);
            }
'''+anchor,1)
    anchor='        glDepthRange(0, 1);'
    assert anchor in s
    s=s.replace(anchor,anchor+'\n        if(vita::traceRender())vita::glCheckpoint("planet_depth_pass");',1)
    render.write_text(s)
texture=root/'src/celengine/texture.cpp'
s=texture.read_text()
if 'Vita B06 texture diagnostics' not in s:
    s='#include <cstdio>\nnamespace vita { void glCheckpoint(const char*); void log(const char*); }\n'+s
    # Avoid asking for automatic mipmaps on compressed base-level textures.
    s=s.replace('if (mipMapMode == AutoMipMaps)\n        glTexParameteri','if (mipmap && !img.isCompressed() && mipMapMode == AutoMipMaps)\n        glTexParameteri',1)
    anchor='''    Texture* tex = CreateTextureFromImage(*img, addressMode, mipMode);'''
    assert anchor in s
    s=s.replace(anchor,'''    // Vita B06 texture diagnostics: identify exact asset and upload format.
    char vitaMsg[512];
    std::snprintf(vitaMsg,sizeof(vitaMsg),"TEXTURE file=%s size=%dx%d format=0x%x compressed=%d levels=%d",filename.c_str(),img->getWidth(),img->getHeight(),(unsigned)img->getFormat(),int(img->isCompressed()),img->getMipLevelCount());
    vita::log(vitaMsg);
    vita::glCheckpoint("texture_before_upload");
'''+anchor+'''
    vita::glCheckpoint(filename.c_str());
    if(tex==NULL){vita::log("TEXTURE upload failed");delete img;return NULL;}
''',1)
    anchor='''    Image* img = LoadImageFromFile(filename);
    if (img == NULL)
        return NULL;'''
    # Restrict to LoadTextureFromFile, not unrelated image loaders.
    i=s.index('Texture* LoadTextureFromFile(')
    assert anchor in s[i:]
    s=s[:i]+s[i:].replace(anchor,'''    Image* img = LoadImageFromFile(filename);
    if (img == NULL)
    {
        vita::log(("TEXTURE missing_or_invalid "+filename).c_str());
        return NULL;
    }''',1)
    texture.write_text(s)

# B08: native RGBA star/glare textures. Avoid legacy luminance, border
# colors and tiny mip levels, which are suspect on the physical Vita.
render=root/'src/celengine/render.cpp'
s=render.read_text()
if 'Vita RGBA glare' not in s:
    for name,sz,expression in [
        ('BuildGaussianDiscTexture',64,'exp(-r*r*30.8f)'),
        ('BuildGaussianGlareTexture',128,'pow(0.66f,r*12.5f)')]:
        a=s.index('static Texture* '+name+'(')
        b=s.index('\n}',a)+2
        s=s[:a]+'''static Texture* '''+name+'''(unsigned int)
{
    // Vita RGBA glare: explicitly initialized, black edges, no mip chain.
    const unsigned size='''+str(sz)+''';
    Image img(GL_RGBA,size,size);
    for(unsigned y=0;y<size;++y)
        for(unsigned x=0;x<size;++x)
        {
            const float dx=(2.0f*(x+0.5f)/size)-1.0f;
            const float dy=(2.0f*(y+0.5f)/size)-1.0f;
            const float r=sqrt(dx*dx+dy*dy);
            const float edge=std::max(0.0f,std::min(1.0f,(1.0f-r)*8.0f));
            const unsigned char v=(unsigned char)(255.0f*edge*'''+expression+''');
            unsigned char* px=img.getPixelRow(y)+4*x;
            px[0]=px[1]=px[2]=v;px[3]=255;
        }
    Texture* result=new ImageTexture(img,Texture::EdgeClamp,Texture::NoMipMaps);
    vita::glCheckpoint("''' +name+''' RGBA");
    vita::log("STAR_GLOW '''+name+''' RGBA8 no_mips");
    return result;
}'''+s[b:]
    render.write_text(s)
texture=root/'src/celengine/texture.cpp'
s=texture.read_text()
if 'Vita explicit RGBA internal format' not in s:
    s=s.replace('case GL_BGRA_EXT:\n        return 4;', 'case GL_BGRA_EXT:\n        return GL_RGBA; // Vita explicit RGBA internal format',1)
    s=s.replace('case GL_BGR_EXT:\n        return 3;', 'case GL_BGR_EXT:\n        return GL_RGB;',1)
    texture.write_text(s)
# Reset wall-clock origin on resume without advancing journeys or time.
core=root/'src/celestia/celestiacore.h'
s=core.read_text()
if 'vitaResetClock' not in s:
    assert '    void tick();' in s
    core.write_text(s.replace('    void tick();','    void tick();\n    void vitaResetClock();',1))
core=root/'src/celestia/celestiacore.cpp'
s=core.read_text()
if 'void CelestiaCore::vitaResetClock' not in s:
    anchor='void CelestiaCore::tick()'
    assert anchor in s
    core.write_text(s.replace(anchor,'void CelestiaCore::vitaResetClock() { sysTime=timer->getTime(); }\n\n'+anchor,1))

# B09: bounded exact CPU geometry cache; keep existing GL buffer ownership.
mesh=root/'src/celengine/lodspheremesh.cpp'
s=mesh.read_text()
if False and 'Vita B09 mesh cache' not in s: # GFX2: use original scalar vertices, no cross-patch cache
    s='#include "neon_lab.h"\n#include <vector>\n#include <cstring>\n'+s
    anchor='    int vindex = 0;\n    for (int phi = phi0; phi <= phi1; phi += ri.step)'
    assert anchor in s
    s=s.replace(anchor,'''    // Vita B09 mesh cache: geometry depends only on patch and UV layout.
    // B15: 32 slots, each at most 512 KiB (16 MiB maximum payload). Never retain GL pointers or texture IDs.
    struct MeshKey {
        int phi,theta,extent,step,attributes,textures,stride;
        float uv[MAX_SPHERE_MESH_TEXTURES*4];
    };
    struct MeshEntry { MeshKey key; std::vector<float> data; unsigned age=0; bool valid=false; };
    static MeshEntry cache[32];
    static unsigned age=0;
    MeshKey key={};
    key.phi=phi0;key.theta=theta0;key.extent=extent;key.step=ri.step;
    key.attributes=ri.attributes;key.textures=nTexturesUsed;key.stride=vertexSize;
    for(int i=0;i<nTexturesUsed;++i){key.uv[4*i]=du[i];key.uv[4*i+1]=dv[i];key.uv[4*i+2]=u0[i];key.uv[4*i+3]=v0[i];}
    const size_t floats=size_t(phiExtent/ri.step+1)*size_t(thetaExtent/ri.step+1)*size_t(vertexSize);
    const size_t bytes=floats*sizeof(float);
    const bool eligible=bytes<=512u*1024u && bytes>0;
    MeshEntry* cached=NULL;
    if(eligible)for(auto& entry:cache)
        if(entry.valid && entry.data.size()==floats && std::memcmp(&entry.key,&key,sizeof(key))==0){cached=&entry;break;}
    vita::meshCacheStats(cached!=NULL,bytes);
    if(cached){std::memcpy(vertices,cached->data.data(),bytes);cached->age=++age;}
    else {
    int vindex = 0;
    for (int phi = phi0; phi <= phi1; phi += ri.step)''',1)
    anchor='''        else
        {
            for (int theta = theta0; theta <= theta1; theta += ri.step)
            {
                float ctheta = cosTheta[theta];'''
    assert anchor in s
    s=s.replace(anchor,'''        else
        {
            int theta=theta0;
            if(vita::neonMesh() && nTexturesUsed==1 && vertexSize==5){
                for(;theta+3*ri.step<=theta1;theta+=4*ri.step){
                    float ct[4],st[4],th[4];
                    for(int k=0;k<4;++k){int t=theta+k*ri.step;ct[k]=cosTheta[t];st[k]=sinTheta[t];th[k]=float(t);}
                    vita::sphere4(cphi,sphi,ct,st,th,u0[0],du[0],v0[0]-phi*dv[0],vertices+vindex);
                    vindex+=20;
                }
            }
            for (; theta <= theta1; theta += ri.step)
            {
                float ctheta = cosTheta[theta];''',1)
    anchor='    if (useVertexBuffers)\n    {\n        vertices = NULL;\n        if (!glx::glUnmapBufferARB(GL_ARRAY_BUFFER_ARB))'
    assert anchor in s
    s=s.replace(anchor,'''    if(eligible && size_t(vindex)==floats){
        MeshEntry* dst=&cache[0];
        for(auto& entry:cache){if(!entry.valid){dst=&entry;break;}if(entry.age<dst->age)dst=&entry;}
        // Allocation failure must never stop rendering.
        dst->valid=false;
        try{dst->data.assign(vertices,vertices+floats);dst->key=key;dst->age=++age;dst->valid=true;}
        catch(const std::bad_alloc&){std::vector<float>().swap(dst->data);}
    }
    }
    if (useVertexBuffers)
    {
        vertices = NULL;
        if (!glx::glUnmapBufferARB(GL_ARRAY_BUFFER_ARB))''',1)
    mesh.write_text(s)


# B11: isolate selected deep sky rendering and bound legacy immediate-mode batches.
# Keep all catalog entries selectable; do not render the complete sky in one frame.
f=root/'src/celengine/render.cpp'
s=f.read_text()
if 'Vita B11 focused DSO' not in s:
    s='#include <cstring>\n#include <cmath>\n#include <algorithm>\n'+s
    start=s.index('    dsoDB->findVisibleDSOs(dsoRenderer,')
    end=s.index(';',start)+1
    s=s[:start]+'''    // Vita B11 focused DSO: isolate one object until native rendering is validated.
    DeepSkyObject* selected=highlightObject.deepsky();
    static DeepSkyObject* previous=NULL;
    if(selected!=previous){
        previous=selected;
        if(selected){
            char msg[128];std::snprintf(msg,sizeof(msg),"DSO_FOCUS begin id=%u type=%s radius_ly=%.6g",selected->getCatalogNumber(),selected->getObjTypeName(),selected->getRadius());vita::log(msg);
        }else vita::log("DSO_FOCUS cleared");
    }
    if(selected){
        const double centerDistance=obsPos.distanceTo(selected->getPosition());
        const double bound=selected->getBoundingSphereRadius();
        const bool galaxy=std::strcmp(selected->getObjTypeName(),"galaxy")==0;
        // B16: a selected galaxy can contain the observer (Milky Way).
        // Do not submit the external billboard model until outside its bound.
        const bool valid=std::isfinite(centerDistance)&&std::isfinite(bound)&&bound>0.0;
        static bool deferred=false;
        const bool wait=!valid||(galaxy&&centerDistance<=bound);
        if(wait!=deferred){vita::log(wait?"DSO_FOCUS deferred inside/invalid bound":"DSO_FOCUS exterior rendering resumed");deferred=wait;}
        if(!wait){
            const double d=std::max(1.0e-6,centerDistance-bound);
            dsoRenderer.process(selected,d,selected->getAbsoluteMagnitude());
            if(vita::traceRender())vita::glCheckpoint("focused_dso");
        }
    }'''+s[end:]
    anchor='            if (brightness < 0)'
    # Limit changes to DSORenderer: positive finite floor for the explicitly selected target.
    start=s.index('void DSORenderer::process(')
    end=s.index('void Renderer::renderDeepSkyObjects(',start)
    part=s[start:end]
    assert anchor in part
    part=part.replace(anchor,'''            if (!std::isfinite(brightness)) brightness=0.3f;
            brightness=max(0.3f, min(brightness, 2.0f)); // selected object only
'''+anchor,1)
    s=s[:start]+part+s[end:]
    f.write_text(s)
f=root/'src/celengine/galaxy.cpp'
s=f.read_text()
if 'Vita B11 bounded sprites' not in s:
    s='namespace vita { void dsoLabRecord(unsigned); }\n'+s
    # Template failures must not dereference a null form when picking.
    anchor='    if (!isVisible())\n        return false;'
    assert anchor in s
    s=s.replace(anchor,'    if (!isVisible() || form == NULL)\n        return false;',1)
    s=s.replace('if (*ellipticalForms)','if (ellipticalForms[eform])')
    anchor='    random_shuffle( galacticPoints->begin() + kmin, galacticPoints->end());'
    assert anchor in s
    s=s.replace(anchor,'    if (galacticPoints->size() > (size_t)kmin)\n        random_shuffle(galacticPoints->begin() + kmin, galacticPoints->end());',1)
    s=s.replace('    assert(galaxyTex != NULL);','    if (galaxyTex == NULL) return;',1)
    start=s.index('void Galaxy::renderGalaxyPointSprites(')
    end=s.index('void Galaxy::renderGalaxyEllipsoid(',start)
    part=s[start:end]
    # Preserve original position, orientation, colour and per-sprite size.
    # Split at quad boundaries to avoid oversized vitaGL legacy batches.
    anchor='    glBegin(GL_QUADS);\n    for (unsigned int i = 0; i < nPoints; ++i)'
    assert anchor in part
    part=part.replace(anchor,'''    // Vita B11 bounded sprites
    unsigned emitted=0;
    unsigned batch=0;
    const unsigned limit=4096; // bounded Vita sprite count
    for (unsigned int i = 0; i < nPoints && emitted < limit; ++i)''',1)
    anchor='        if (screenFrac < 0.1f)\n        {'
    assert anchor in part
    part=part.replace(anchor,anchor+'\n            if(batch==0)glBegin(GL_QUADS);',1)
    anchor='            glTexCoord2f(0, 1);          glVertex(p + (v3 * size));'
    assert anchor in part
    part=part.replace(anchor,anchor+'\n            ++emitted;\n            if(++batch==64){glEnd();batch=0;}',1)
    anchor='    glEnd();\n}'
    assert anchor in part
    part=part.replace(anchor,'    if(batch)glEnd();\n    vita::dsoLabRecord(emitted);\n}',1)
    s=s[:start]+part+s[end:]
    f.write_text(s)
f=root/'src/celengine/globular.cpp'
s=f.read_text()
if 'Vita B11 bounded sprites' not in s:
    s='namespace vita { void dsoLabRecord(unsigned); }\n'+s
    s=s.replace('    assert(centerTex[ic] != NULL);','    if(centerTex[ic] == NULL)return;',1)
    s=s.replace('    assert(globularTex != NULL);','    if(globularTex == NULL)return;',1)
    start=s.index('    int pow2 = 128;')
    end=s.index('unsigned int Globular::getRenderMask()',start)
    part=s[start:end]
    anchor='    glBegin(GL_QUADS);\n\n    for (unsigned int i = 0; i < nPoints; ++i)'
    assert anchor in part
    part=part.replace(anchor,'''    // Vita B11 bounded sprites
    unsigned batch=0,emitted=1;
    for (unsigned int i = 0; i < nPoints && i < 2048; ++i)''',1)
    anchor='        glColor4f(col.red(), col.green(), col.blue(),'
    assert anchor in part
    part=part.replace(anchor,'        if(batch==0)glBegin(GL_QUADS);\n'+anchor,1)
    anchor='        starSize = saveSize;'
    assert anchor in part
    part=part.replace(anchor,anchor+'\n        ++emitted;\n        if(++batch==64){glEnd();batch=0;}',1)
    anchor='    glEnd();\n}'
    assert anchor in part
    part=part.replace(anchor,'    if(batch)glEnd();\n    vita::dsoLabRecord(emitted);\n}',1)
    s=s[:start]+part+s[end:]
    f.write_text(s)


# B12: batch planet sphere row strips without changing vertex geometry or textures.
f=root/'src/celengine/lodspheremesh.cpp'
s=f.read_text()
if False and 'Vita B12 joined strips' not in s: # GFX2: no joined degenerate strips
    s='#include "sphere_batch.h"\n#include <psp2/kernel/processmgr.h>\n#include <cstdio>\nnamespace vita { void log(const char*); }\n'+s
    anchor='''    for (int i = 0; i < nRings; i++)
    {
        glDrawElements(GL_QUAD_STRIP,
                       (nSlices + 1) * 2,
                       GL_UNSIGNED_SHORT,
                       indexBase + (nSlices + 1) * 2 * i);
    }'''
    assert anchor in s
    s=s.replace(anchor,'''    // Vita B12 joined strips: all original triangles, one submission per patch.
    // Only use client index arrays here; retain the legacy VBO path unchanged.
    struct StripCache {
        unsigned rings=0,slices=0;
        std::vector<unsigned short> indices;
    };
    static StripCache strips[4];
    static unsigned next=0;
    static unsigned samples=0,oldCalls=0,newCalls=0;
    static unsigned long long drawUs=0;
    const auto started=sceKernelGetProcessTimeWide();
    const std::vector<unsigned short>* joined=NULL;
    if(!useVertexBuffers && nRings>0 && nSlices>0){
        for(auto& e:strips)
            if(e.rings==(unsigned)nRings && e.slices==(unsigned)nSlices && !e.indices.empty()){joined=&e.indices;break;}
        if(!joined){
            auto& e=strips[next++%4];e.rings=e.slices=0;
            try{
                if(vita::buildSphereStrip(nRings,nSlices,e.indices)){
                    e.rings=nRings;e.slices=nSlices;joined=&e.indices;
                }
            }catch(const std::bad_alloc&){std::vector<unsigned short>().swap(e.indices);}
        }
    }
    unsigned actualCalls=0;
    if(joined){
        glDrawElements(GL_TRIANGLE_STRIP,(GLsizei)joined->size(),GL_UNSIGNED_SHORT,joined->data());
        actualCalls=1;
    }else{
        for(int i=0;i<nRings;++i){
            glDrawElements(GL_QUAD_STRIP,(nSlices+1)*2,GL_UNSIGNED_SHORT,indexBase+(nSlices+1)*2*i);
            ++actualCalls;
        }
    }
    if(nRings>0){
        ++samples;oldCalls+=(unsigned)nRings;newCalls+=actualCalls;
        drawUs+=sceKernelGetProcessTimeWide()-started;
        if(samples==240){
            char msg[160];std::snprintf(msg,sizeof(msg),"SPHERE_BATCH patches=%u old_draws=%u actual_draws=%u submit_us=%llu",samples,oldCalls,newCalls,drawUs);vita::log(msg);
            samples=oldCalls=newCalls=0;drawUs=0;
        }
    }''',1)
    f.write_text(s)

# B13: use a star-facing arrival for explicitly requested body overviews.
f=root/'src/celengine/observer.cpp'
s=f.read_text()
if 'Vita B13 illuminated arrival' not in s:
    s='#include <cmath>\n#include "body.h"\n#include "star.h"\n'+s
    start=s.index('void Observer::gotoSelection(const Selection& selection,\n                             double gotoTime,\n                             double distance,')
    end=s.index('void Observer::gotoSelectionGC(',start)
    part=s[start:end]
    anchor='''        Vec3d v = pos - getPosition();
        v.normalize();'''
    assert anchor in part
    part=part.replace(anchor,'''        // Vita B13 illuminated arrival: camera on the host-star side.
        Vec3d v = pos - getPosition();
        if(selection.body()){
            PlanetarySystem* ps=selection.body()->getSystem();
            for(unsigned depth=0;ps&&depth<64;++depth){
                if(ps->getStar()){
                    Vec3d light=pos-Selection(ps->getStar()).getPosition(getTime());
                    if(light.length()>0.0&&std::isfinite(light.length()))v=light;
                    break;
                }
                Body* primary=ps->getPrimaryBody();
                if(!primary)break;
                ps=primary->getSystem();
            }
        }
        if(!(v.length()>0.0)||!std::isfinite(v.length()))v=Vec3d(0,0,1);
        v.normalize();
        if(upFrame==ObserverFrame::Universal&&std::abs(v.y)>0.98)
            up=Vec3f(1,0,0);''',1)
    s=s[:start]+part+s[end:]
    f.write_text(s)
# Display the console RTC offset without relying on libc's unavailable time zone database.
f=root/'src/celestia/celestiacore.cpp'
s=f.read_text()
if 'Vita B13 RTC display' not in s:
    anchor='        astro::Date d = timeZoneBias != 0?astro::TDBtoLocal(tdb):astro::TDBtoUTC(tdb);'
    assert anchor in s
    s=s.replace(anchor,'''        // Vita B13 RTC display: only the display changes; astronomical TDB is untouched.
        astro::Date d=astro::TDBtoUTC(tdb);
        if(timeZoneBias!=0){
            d=astro::Date(double(d)+astro::secsToDays(timeZoneBias));
            d.utc_offset=timeZoneBias;d.tzname=timeZoneName;
        }''',1)
    f.write_text(s)
# Open clusters have no mesh in the original engine. Always show the actual
# selected catalog object's label instead of pretending a missing mesh exists.
f=root/'src/celengine/render.cpp'
s=f.read_text()
if 'Vita B13 focused cluster label' not in s:
    start=s.index('void DSORenderer::process(')
    end=s.index('void Renderer::renderDeepSkyObjects(',start)
    part=s[start:end]
    anchor='        if (appMagEff < labelThresholdMag)'
    assert anchor in part
    part=part.replace(anchor,'''        // Vita B13 focused cluster label
        const bool openCluster=(labelMask==Renderer::OpenClusterLabels);
        if (openCluster || appMagEff < labelThresholdMag)''',1)
    anchor='            if (distr > 1.0f)'
    assert anchor in part
    part=part.replace(anchor,'            if(openCluster)distr=1.0f;\n'+anchor,1)
    part=part.replace('brightness=max(0.3f, min(brightness, 2.0f));','brightness=max(0.5f, min(brightness, 2.0f));',1)
    s=s[:start]+part+s[end:]
    f.write_text(s)

# Do not force a tracking lookAt during travel or when the direction is singular.
f=root/'src/celengine/observer.cpp'
s=f.read_text()
if 'Vita B13 tracking guard' not in s:
    anchor='''    if (!trackObject.empty())
    {
        Vec3d up = Vec3d(0, 1, 0) * getOrientation().toMatrix3();
        Vec3d viewDir = trackObject.getPosition(getTime()) - getPosition();'''
    assert anchor in s
    s=s.replace(anchor,'''    // Vita B13 tracking guard
    if (!trackObject.empty() && observerMode != Travelling)
    {
        Vec3d up = Vec3d(0, 1, 0) * getOrientation().toMatrix3();
        Vec3d viewDir = trackObject.getPosition(getTime()) - getPosition();
        const double len=viewDir.length();
        if(!(len>0.0)||!std::isfinite(len))return;
        const Vec3d direction=viewDir*(1.0/len);
        if(std::abs(direction*up)>0.98)
            up=std::abs(direction.y)>0.98?Vec3d(1,0,0):Vec3d(0,1,0);''',1)
    f.write_text(s)

# B14 storage-backed archive; stable pointers, bounded cache, no frame-time I/O.
f=root/'src/celengine/stardb.h'
t=f.read_text()
if 'vitaArchiveCount' not in t:
    t=t.replace('#include <map>','#include <map>\n#include <memory>\n#include <cstdio>',1)
    t=t.replace('    Star* find(uint32 catalogNumber) const;', '''    Star* find(uint32 catalogNumber) const;
    unsigned vitaArchiveCount() const;
    bool vitaArchiveId(unsigned row,uint32& id) const;
    void vitaArchiveFocus(const Star* star) const;
    bool vitaArchiveHas(uint32 id) const;''',1)
    t=t.replace('    int nStars;', '''    mutable std::map<uint32,std::unique_ptr<Star>> vitaExtra;
    mutable FILE* vitaArchive=nullptr;
    mutable unsigned vitaArchiveSize=0;
    mutable const Star* vitaFocused=nullptr;
    bool vitaOpenArchive() const;
    Star* vitaLoadStar(uint32 id) const;
    int nStars;''',1)
    f.write_text(t)
f=root/'src/celengine/stardb.cpp'
t=f.read_text()
if 'Vita B14 archive' not in t:
    t='#include <new>\n'+t
    anchor='StarDatabase::~StarDatabase()\n{'
    assert anchor in t
    t=t.replace(anchor,anchor+'\n    if(vitaArchive)std::fclose(vitaArchive);',1)
    start=t.index('Star* StarDatabase::find(uint32 catalogNumber) const')
    end=t.index('uint32 StarDatabase::findCatalogNumberByName',start)
    part=t[start:end]
    assert 'return NULL;' in part
    part=part.replace('return NULL;','return vitaLoadStar(catalogNumber);',1)
    t=t[:start]+part+t[end:]
    t=t[:start]+'''// Vita B14 archive
namespace {
struct VitaStarRecord { uint32 id; float x,y,z; int16 mag; uint16 spectral; };
static_assert(sizeof(VitaStarRecord)==20,"star record layout");
}
bool StarDatabase::vitaOpenArchive() const {
    if(vitaArchive)return true;
    FILE* fp=std::fopen("app0:data/stars-full.dat","rb");
    if(!fp)return false;
    char magic[8];uint16 ver=0;uint32 count=0;
    if(std::fread(magic,1,8,fp)!=8||std::memcmp(magic,"CELSTARS",8)||
       std::fread(&ver,2,1,fp)!=1||ver!=0x100||std::fread(&count,4,1,fp)!=1||
       count<100000||count>10000000||std::fseek(fp,0,SEEK_END)!=0||
       std::ftell(fp)!=long(14+20*count)){
        std::fclose(fp);return false;
    }
    vitaArchive=fp;vitaArchiveSize=count;
    char msg[100];std::snprintf(msg,sizeof(msg),"STAR_ARCHIVE ready records=%u",count);vita::log(msg);
    return true;
}
unsigned StarDatabase::vitaArchiveCount() const{return vitaOpenArchive()?vitaArchiveSize:0;}
bool StarDatabase::vitaArchiveId(unsigned row,uint32& id) const{
    if(!vitaOpenArchive()||row>=vitaArchiveSize)return false;
    return std::fseek(vitaArchive,14L+20L*row,SEEK_SET)==0&&std::fread(&id,4,1,vitaArchive)==1;
}
bool StarDatabase::vitaArchiveHas(uint32 id) const{return vitaExtra.find(id)!=vitaExtra.end();}
void StarDatabase::vitaArchiveFocus(const Star* star) const{
    vitaFocused=star&&vitaArchiveHas(star->getCatalogNumber())?star:nullptr;
}
Star* StarDatabase::vitaLoadStar(uint32 id) const{
    auto it=vitaExtra.find(id);if(it!=vitaExtra.end())return it->second.get();
    if(id==Star::InvalidCatalogNumber||!vitaOpenArchive()||vitaExtra.size()>=8192)return nullptr;
    unsigned lo=0,hi=vitaArchiveSize;
    while(lo<hi){unsigned mid=lo+(hi-lo)/2;uint32 n=0;if(!vitaArchiveId(mid,n))return nullptr;if(n<id)lo=mid+1;else hi=mid;}
    VitaStarRecord rec{};
    if(lo>=vitaArchiveSize||std::fseek(vitaArchive,14L+20L*lo,SEEK_SET)!=0||
       std::fread(&rec,sizeof(rec),1,vitaArchive)!=1||rec.id!=id)return nullptr;
    StellarClass sc;if(!sc.unpack(rec.spectral))return nullptr;
    StarDetails* details=StarDetails::GetStarDetails(sc);if(!details)return nullptr;
    std::unique_ptr<Star> star(new(std::nothrow) Star);if(!star)return nullptr;
    star->setCatalogNumber(id);star->setPosition(rec.x,rec.y,rec.z);
    star->setAbsoluteMagnitude(float(rec.mag)/256.0f);star->setDetails(details);
    Star* result=star.get();vitaExtra.emplace(id,std::move(star));
    char msg[128];std::snprintf(msg,sizeof(msg),"STAR_ARCHIVE loaded id=%u cached=%u",id,(unsigned)vitaExtra.size());vita::log(msg);
    return result;
}
'''+t[start:]
    anchor='''                                      STAR_OCTREE_ROOT_SIZE);
}'''
    assert anchor in t
    t=t.replace(anchor,'''                                      STAR_OCTREE_ROOT_SIZE);
    if(vitaFocused){
        const Point3f p=vitaFocused->getPosition();
        bool inside=true;
        for(int i=0;i<5;++i)
            if(frustumPlanes[i].normal*Vec3f(p.x,p.y,p.z)-frustumPlanes[i].d<0)inside=false;
        const float d=position.distanceTo(p);
        const float mag=astro::absToAppMag(vitaFocused->getAbsoluteMagnitude(),std::max(d,1.0e-9f));
        if(inside&&(mag<limitingMag||d<1.0f))starHandler.process(*vitaFocused,d,mag);
    }
}''',1)
    anchor='''                                    STAR_OCTREE_ROOT_SIZE);
}'''
    assert anchor in t
    t=t.replace(anchor,'''                                    STAR_OCTREE_ROOT_SIZE);
    if(vitaFocused){
        float d=position.distanceTo(vitaFocused->getPosition());
        if(d<radius)starHandler.process(*vitaFocused,d,astro::absToAppMag(vitaFocused->getAbsoluteMagnitude(),std::max(d,1.0e-9f)));
    }
}''',1)
    f.write_text(t)
# B14 lightweight atmosphere and eclipse approximation; no shadow texture passes.
f=root/'src/celengine/render.cpp'
t=f.read_text()
if 'Vita B14 lightweight effects' not in t:
    t=t.replace('static const int MaxSkySlices = 180;','static const int MaxSkySlices = 96;',1)
    t=t.replace('static const int MinSkySlices = 30;','static const int MinSkySlices = 24;',1)
    t=t.replace('int nRings = min(1 + (int) pixSize / 5, 6);','int nRings = min(1 + (int) pixSize / 8, 4);',1)
    t=t.replace('nRings += 12;','nRings += 6;',1)
    anchor='''        renderObject(pos, distance, now,
                     cameraOrientation, nearPlaneDistance, farPlaneDistance,
                     rp, lights);'''
    assert anchor in t
    t=t.replace(anchor,'''        // Vita B14 lightweight effects: approximate parent eclipses in lighting.
        if(body.getSystem()&&discSizeInPixels>=8.0f&&lights.nLights>0){
            const Body* parent=body.getSystem()->getPrimaryBody();
            if(parent&&parent->extant(now)&&parent->isEllipsoid()){
                const Vec3d toParent=parent->getAstrocentricPosition(now)-body.getAstrocentricPosition(now);
                const double pd=toParent.length();
                for(unsigned li=0;li<lights.nLights;++li){
                    const auto lp=lights.lights[li].position;
                    const Vec3d toLight(lp.x,lp.y,lp.z);
                    const double ld=toLight.length();
                    if(pd>parent->getRadius()&&ld>pd&&toParent*toLight>0){
                        const double cosAngle=(toParent*toLight)/(pd*ld);
                        const double angle=acos(max(-1.0,min(1.0,cosAngle)));
                        const double occ=asin(min(1.0,double(parent->getRadius())/pd));
                        const double sun=max(1.0e-7,double(lights.lights[li].apparentSize));
                        const double cover=max(0.0,min(1.0,(occ+sun-angle)/(2*sun)));
                        const double fraction=min(1.0,occ*occ/(sun*sun));
                        lights.lights[li].irradiance*=float(1.0-0.85*cover*fraction);
                    }
                }
            }
        }
'''+anchor,1)
    f.write_text(t)
# Graphics hotfix: legacy indexed client draws on VitaGL. Preserve topology and
# never truncate an index that exceeds the unsigned-short range.
f=root/'src/celengine/rendcontext.cpp'
if f.exists():
    t=f.read_text()
    if 'Vita safe client model indices' not in t:
        pattern=r'glDrawElements\(\s*([^,]+),\s*group\.nIndices,\s*GL_UNSIGNED_INT,\s*group\.indices\s*\);'
        def model_indices(m):
            mode=m.group(1)
            return '''// Vita safe client model indices
        {
            bool narrow=group.indices!=NULL&&group.nIndices>0;
            for(unsigned i=0;narrow&&i<group.nIndices;++i)
                narrow=group.indices[i]<=65535u;
            if(narrow){
                static std::vector<unsigned short> indices16;
                indices16.resize(group.nIndices);
                for(unsigned i=0;i<group.nIndices;++i)
                    indices16[i]=static_cast<unsigned short>(group.indices[i]);
                glDrawElements('''+mode+''',group.nIndices,GL_UNSIGNED_SHORT,indices16.data());
            }else if(group.indices&&group.nIndices){
                '''+m.group(0)+'''
            }
        }'''
        t,n=re.subn(pattern,model_indices,t)
        if n:
            f.write_text('#include <vector>\n'+t)
        print('Vita safe client model index sites:',n)
# The atmosphere uses a small bounded client mesh; narrow its indices without
# modifying the vertex layout, colors or the selected texture assets.
f=root/'src/celengine/render.cpp'
t=f.read_text()
if 'Vita safe sky indices' not in t:
    pattern=r'glDrawElements\(\s*GL_QUAD_STRIP,\s*\(nSlices\s*\+\s*1\)\s*\*\s*2,\s*GL_UNSIGNED_INT,\s*&skyIndices\[\(nSlices\s*\+\s*1\)\s*\*\s*2\s*\*\s*i\]\s*\);'
    def sky_indices(m):
        return '''// Vita safe sky indices
            {
                const unsigned count=(nSlices+1)*2;
                const auto* src=&skyIndices[count*i];
                bool narrow=true;
                for(unsigned k=0;k<count;++k)if(src[k]>65535u){narrow=false;break;}
                if(narrow){
                    static std::vector<unsigned short> idx16;
                    idx16.resize(count);
                    for(unsigned k=0;k<count;++k)idx16[k]=static_cast<unsigned short>(src[k]);
                    glDrawElements(GL_QUAD_STRIP,count,GL_UNSIGNED_SHORT,idx16.data());
                }else{
                    '''+m.group(0)+'''
                }
            }'''
    t,n=re.subn(pattern,sky_indices,t)
    if n:
        f.write_text('#include <vector>\n'+t)
    print('Vita safe sky index sites:',n)

# B17: log entry into the original comet tail renderer (not proof of pixels).
f=root/'src/celengine/render.cpp'
t=f.read_text()
if 'Vita B17 comet telemetry' not in t:
    pattern=r'(void\s+Renderer::renderCometTail\s*\([^)]*\)\s*\{)'
    t,n=re.subn(pattern,lambda m:m.group(1)+'''
    // Vita B17 comet telemetry
    if(vita::traceRender())vita::log("COMET_TAIL original renderer entered");
''',t,count=1)
    if n!=1: raise RuntimeError("Missing original comet tail renderer")
    f.write_text(t)
# Record actual index selection in the model draw path. The log is sampled,
# so it does not add per-triangle I/O to the normal renderer.
f=root/'src/celengine/rendcontext.cpp'
t=f.read_text()
if 'Vita B17 model telemetry' not in t:
    anchor='                glDrawElements('
    start=t.index('// Vita safe client model indices')
    end=t.index('indices16.data());',start)+len('indices16.data());')
    section=t[start:end]
    assert anchor in section
    section=section.replace(anchor,'                if(vita::traceRender()){char msg[96];std::snprintf(msg,sizeof(msg),"MODEL_DRAW indices=%u type=u16",(unsigned)group.nIndices);vita::log(msg);}\n'+anchor,1)
    t=t[:start]+section+t[end:]
    f.write_text('#include <cstdio>\nnamespace vita { bool traceRender(); void log(const char*); }\n'+t)

# B18: reject truly behind-camera bounds before partition construction.
# Legacy Celestia camera coordinates look down negative Z.
f=root/'src/celengine/render.cpp'
t=f.read_text()
if 'Vita B18 depth validation' not in t:
    anchor='''                *notCulled = *iter;
                notCulled++;
#ifdef USE_HDR
                if (iter->discSizeInPixels'''
    assert anchor in t
    t=t.replace(anchor,'''                // Vita B18 depth validation: never discard a sphere that
                // intersects the forward half-space (farZ < 0).
                if(!std::isfinite(iter->farZ)||!std::isfinite(iter->nearZ)||iter->farZ>=0.0f)
                    continue;
                if(iter->nearZ>=0.0f||iter->nearZ<=iter->farZ)
                    iter->nearZ=iter->farZ*0.5f;
'''+anchor,1)
    anchor='''        vector<Annotation>::iterator annotation = depthSortedAnnotations.begin();'''
    assert anchor in t
    t=t.replace(anchor,'''        // Sanitize final clip bounds before constructing both GL projection
        // and the interval frustum. Preserve interval order and traversal.
        for(auto& p:depthPartitions){
            if(!std::isfinite(p.farZ)||p.farZ>=0.0f)p.farZ=-MinNearPlaneDistance;
            if(!std::isfinite(p.nearZ)||p.nearZ>=0.0f)
                p.nearZ=-std::min(MinNearPlaneDistance,-p.farZ*0.5f);
            if(p.nearZ<=p.farZ)p.nearZ=p.farZ*0.5f;
        }
'''+anchor,1)
    # Protect the comet path from an empty light list and degenerate vectors.
    anchor='    Point3f cometPoints[MaxCometTailPoints];'
    assert anchor in t
    t=t.replace(anchor,'''    if(lightSourceList.empty()||!std::isfinite(discSizeInPixels))return;
'''+anchor,1)
    anchor='    float fadeDistance = 1.0f / (float) (COMET_TAIL_ATTEN_DIST_SOL * sqrt(irradiance_max));'
    assert anchor in t
    t=t.replace(anchor,'''    if(!(irradiance_max>0.0f)||!std::isfinite(irradiance_max))return;
'''+anchor,1)
    anchor='    float dustTailRadius = dustTailLength * 0.1f;'
    assert anchor in t
    t=t.replace(anchor,'''    if(!(dustTailLength>0.0f)||!std::isfinite(dustTailLength))return;
'''+anchor,1)
    # Preserve the existing physical tail length, taper and brightness.
    # Bound tessellation to half the original maximum, without changing the
    # existing normalized paraboloid coordinate.
    t=t.replace('int nTailPoints = (int) (MaxCometTailPoints * lod);',
                'int nTailPoints = std::max(4, (int) (60 * lod));',1)
    t=t.replace('int nTailSlices = (int) (CometTailSlices * lod);',
                'int nTailSlices = std::max(8, (int) (24 * lod));',1)
    t=t.replace('square((float) i / (float) MaxCometTailPoints)',
                'square((float) i * lod / (float) nTailPoints)',1)
    f.write_text(t)

# B18: distinguish actual image decode/file read from GL submission.
f=root/'src/celengine/texture.cpp'
t=f.read_text()
if 'Vita B18 texture timing' not in t:
    start=t.index('Texture* LoadTextureFromFile(')
    end=t.index('Texture* LoadHeightMapFromFile(',start)
    part=t[start:end]
    anchor='    Image* img = LoadImageFromFile(filename);'
    assert anchor in part
    part=part.replace(anchor,'''    // Vita B18 texture timing
    const auto vitaDecodeStart=sceKernelGetProcessTimeWide();
'''+anchor+'''
    const auto vitaDecodeEnd=sceKernelGetProcessTimeWide();''',1)
    anchor='    Texture* tex = CreateTextureFromImage(*img, addressMode, mipMode);'
    assert anchor in part
    part=part.replace(anchor,'''    if(!vita::allowTextureUpload((unsigned)img->getWidth(),(unsigned)img->getHeight(),
         (unsigned)(img->getMipLevelCount()>0?img->getMipLevelCount():1))){
        delete img;return NULL;
    }
    const auto vitaUploadStart=sceKernelGetProcessTimeWide();
'''+anchor+'''
    const auto vitaUploadEnd=sceKernelGetProcessTimeWide();
    vita::sampleTextureMemory();
    std::snprintf(vitaMsg,sizeof(vitaMsg),"TEXTURE_TIMING file=%s read_decode_us=%llu upload_submit_us=%llu",filename.c_str(),(unsigned long long)(vitaDecodeEnd-vitaDecodeStart),(unsigned long long)(vitaUploadEnd-vitaUploadStart));
    vita::log(vitaMsg);''',1)
    t=t[:start]+part+t[end:]
    f.write_text('#include <psp2/kernel/processmgr.h>\nnamespace vita { bool allowTextureUpload(unsigned,unsigned,unsigned); void sampleTextureMemory(); }\n'+t)

# B18: coarse CPU-side stage timers. Report accumulated wall time, not GPU
# execution time; nested body stages include their own submission costs.
f=root/'src/celengine/render.cpp'
t=f.read_text()
if 'Vita B18 stage timing' not in t:
    t='''#include <psp2/kernel/processmgr.h>
#include <cstdio>
namespace vita {
void log(const char*);
namespace {
struct StageStats { unsigned count; unsigned long long total,peak; };
StageStats stageStats[5]={};
struct StageTimer {
    unsigned slot; unsigned long long start;
    explicit StageTimer(unsigned i):slot(i),start(sceKernelGetProcessTimeWide()){}
    ~StageTimer(){auto dt=sceKernelGetProcessTimeWide()-start;auto& s=stageStats[slot];++s.count;s.total+=dt;if(dt>s.peak)s.peak=dt;}
};
}
void reportRenderStages(unsigned frame){
    const char* names[]={"stars","body","orbit","dso","comet"};
    for(unsigned i=0;i<5;++i){
        auto& s=stageStats[i];
        if(s.count){char msg[160];std::snprintf(msg,sizeof(msg),"RENDER_STAGE frames=%u stage=%s calls=%u total_us=%llu peak_us=%llu",frame,names[i],s.count,s.total,s.peak);log(msg);}
        s=StageStats{};
    }
}
}
'''+t
    for name,slot in [('renderStars',0),('renderPointStars',0),('renderObject',1),('renderOrbit',2),('renderDeepSkyObjects',3),('renderCometTail',4)]:
        pattern=r'(void\s+Renderer::'+name+r'\s*\([^)]*\)\s*\{)'
        t,n=re.subn(pattern,lambda m:m.group(1)+'\n    vita::StageTimer vitaStageTimer('+str(slot)+'); // Vita B18 stage timing\n',t,count=1)
        if n!=1:raise RuntimeError('Missing stage '+name)
    f.write_text(t)

# B19: model-owned immutable index cache. The lifetime follows the primitive
# group, and remapping invalidates it; no address-keyed cache survives eviction.
f=root/'src/celengine/mesh.h'
t=f.read_text()
if 'vitaIndices16' not in t:
    anchor='        uint32 nIndices;'
    assert anchor in t
    t=t.replace(anchor,anchor+'''
        mutable std::vector<unsigned short> vitaIndices16;
        mutable bool vitaIndicesChecked=false;
''',1)
    f.write_text(t)
f=root/'src/celengine/mesh.cpp'
t=f.read_text()
if 'Vita B19 remap invalidation' not in t:
    anchor='            group->indices[i] = indexMap[group->indices[i]];'
    assert anchor in t
    # Clear once before remapping each group, rather than once per index.
    start=t.rfind('PrimitiveGroup* group = *iter;',0,t.index(anchor))
    assert start>=0
    end=start+len('PrimitiveGroup* group = *iter;')
    t=t[:end]+'''
        group->vitaIndicesChecked=false; // Vita B19 remap invalidation
        group->vitaIndices16.clear();'''+t[end:]
    f.write_text(t)
f=root/'src/celengine/rendcontext.cpp'
t=f.read_text()
if 'Vita B19 model cache' not in t:
    start=t.index('            bool narrow=group.indices')
    end=t.index('            }else if(group.indices&&group.nIndices){',start)
    old=t[start:end]
    mode=re.search(r'glDrawElements\(([^,]+),group.nIndices,GL_UNSIGNED_SHORT,indices16.data\(\)\);',old)
    assert mode
    t=t[:start]+'''            // Vita B19 model cache: build once for each primitive group.
            if(!group.vitaIndicesChecked){
                group.vitaIndicesChecked=true;
                bool narrow=group.indices!=NULL&&group.nIndices>0;
                for(unsigned i=0;narrow&&i<group.nIndices;++i)
                    narrow=group.indices[i]<=65535u;
                if(narrow&&group.nIndices<=1048576u){
                    group.vitaIndices16.resize(group.nIndices);
                    for(unsigned i=0;i<group.nIndices;++i)
                        group.vitaIndices16[i]=static_cast<unsigned short>(group.indices[i]);
                    ++vita::modelBuilds;
                }
            }
            if(!group.vitaIndices16.empty()){
                ++vita::modelDraws;vita::modelIndexCount+=group.nIndices;
                if(group.vitaHubbleGroup){++vita::hubbleDraws;vita::hubbleIndices+=group.nIndices;}
                glDrawElements('''+mode.group(1)+''',group.nIndices,GL_UNSIGNED_SHORT,group.vitaIndices16.data());
'''+t[end:]
    t='''#include <cstdio>
namespace vita {
void log(const char*);
unsigned modelBuilds=0,modelDraws=0,hubbleDraws=0;
unsigned long long modelIndexCount=0,hubbleIndices=0;
void reportModels(unsigned frame){
    if(modelDraws||modelBuilds){
        char msg[160];std::snprintf(msg,sizeof(msg),"MODEL_STATS frames=%u draws=%u builds=%u indices=%llu",frame,modelDraws,modelBuilds,modelIndexCount);log(msg);
    }
    if(hubbleDraws){char msg[140];std::snprintf(msg,sizeof(msg),"HUBBLE_DRAW_STATS frames=%u draws=%u indices=%llu",frame,hubbleDraws,hubbleIndices);log(msg);}
    modelBuilds=modelDraws=hubbleDraws=0;modelIndexCount=hubbleIndices=0;
}
}
'''+t
    f.write_text(t)

# B21: combine adjacent compatible triangle groups and meshes at load time.
# Original vertex order, material indices and triangle order are retained.
# No reordering across transparent or incompatible material/vertex layouts.
f=root/'src/celengine/mesh.h'
t=f.read_text()
if 'vitaOwnedIndices' not in t:
    t=t.replace('        mutable bool vitaIndicesChecked=false;', '''        mutable bool vitaIndicesChecked=false;
        // B21 owns only newly constructed batching indices. Legacy ownership unchanged.
        std::vector<uint32> vitaOwnedIndices;''',1)
    f.write_text(t)
f=root/'src/celengine/mesh.cpp'
t=f.read_text()
if 'Vita B21 group batching' not in t:
    t='#include <memory>\n#include <cstdio>\nnamespace vita { void log(const char*); }\n'+t
    anchor='    sort(groups.begin(), groups.end(), PrimitiveGroupComparator());'
    assert anchor in t
    t=t.replace(anchor,anchor+'''
    // Vita B21 group batching: concatenate only consecutive complete
    // triangle lists with identical material. Preserve triangle order,
    // including alpha-blended surfaces, and leave all other modes alone.
    const unsigned before=groups.size();
    for(size_t first=0;first<groups.size();){
        const auto* base=groups[first];
        if(base->prim!=TriList||!base->indices||!base->nIndices||
           base->nIndices%3||base->nIndices>60000u){++first;continue;}
        size_t end=first;unsigned count=0;
        for(;end<groups.size();++end){
            const auto* g=groups[end];
            if(g->prim!=TriList||g->materialIndex!=base->materialIndex||
               !g->indices||!g->nIndices||g->nIndices%3||g->nIndices>60000u-count)break;
            bool valid=true;
            for(unsigned k=0;k<g->nIndices;++k)if(g->indices[k]>=nVertices){valid=false;break;}
            if(!valid)break;
            count+=g->nIndices;
        }
        if(end-first<2){++first;continue;}
        std::unique_ptr<PrimitiveGroup> merged(new PrimitiveGroup());
        merged->prim=TriList;merged->materialIndex=base->materialIndex;merged->nIndices=count;
        merged->vitaOwnedIndices.reserve(count);
        for(size_t j=first;j<end;++j){
            const auto* g=groups[j];
            merged->vitaOwnedIndices.insert(merged->vitaOwnedIndices.end(),g->indices,g->indices+g->nIndices);
        }
        merged->indices=merged->vitaOwnedIndices.data();
        for(size_t j=first;j<end;++j)delete groups[j];
        groups[first]=merged.release();
        groups.erase(groups.begin()+first+1,groups.begin()+end);
        ++first;
    }
    if(before!=groups.size()){
        char msg[112];std::snprintf(msg,sizeof(msg),"MODEL_GROUP_BATCH before=%u after=%u",before,(unsigned)groups.size());
        vita::log(msg);
    }
''',1)
    f.write_text(t)
f=root/'src/celengine/model.cpp'
t=f.read_text()
if 'Vita B21 model batching' not in t:
    t='#include <cstring>\n#include <memory>\n#include <cstdio>\n#include <stdint.h>\nnamespace vita { void log(const char*); }\n'+t
    anchor='    sort(meshes.begin(), meshes.end(), MeshComparatorAdapter(comparator));'
    assert anchor in t
    t=t.replace(anchor,anchor+'''
    // Vita B21 model batching: preserve the already sorted draw sequence.
    // Merge only complete contiguous runs of identical material and layout.
    auto sameLayout=[](const Mesh::VertexDescription& a,const Mesh::VertexDescription& b){
        if(a.stride!=b.stride||a.nAttributes!=b.nAttributes)return false;
        for(unsigned k=0;k<a.nAttributes;++k)
            if(a.attributes[k].semantic!=b.attributes[k].semantic||
               a.attributes[k].format!=b.attributes[k].format||
               a.attributes[k].offset!=b.attributes[k].offset)return false;
        return true;
    };
    auto eligible=[&](const Mesh* mesh,uint32 material){
        if(!mesh||!mesh->getVertexData()||!mesh->getVertexCount()||
           !mesh->getVertexStride()||!mesh->getGroupCount()||
           mesh->getVertexCount()>65535u||material>=materials.size()||
           !materials[material]||materials[material]->opacity!=1.0f||
           materials[material]->blend!=Mesh::NormalBlend)return false;
        for(unsigned g=0;g<mesh->getGroupCount();++g){
            const auto* group=mesh->getGroup(g);
            if(!group||group->materialIndex!=material||group->prim!=Mesh::TriList||
               !group->indices||!group->nIndices||group->nIndices%3)return false;
            for(unsigned k=0;k<group->nIndices;++k)
                if(group->indices[k]>=mesh->getVertexCount())return false;
        }
        return true;
    };
    const unsigned oldMeshes=meshes.size();
    unsigned beforeGroups=0,afterGroups=0;
    for(auto* mesh:meshes)beforeGroups+=mesh->getGroupCount();
    for(size_t first=0;first<meshes.size();){
        Mesh* base=meshes[first];
        if(!base->getGroupCount()){++first;continue;}
        const uint32 material=base->getGroup(0)->materialIndex;
        if(!eligible(base,material)){++first;continue;}
        const auto& layout=base->getVertexDescription();
        size_t end=first;unsigned vertices=0,indices=0,groups=0;
        for(;end<meshes.size();++end){
            auto* mesh=meshes[end];
            if(!sameLayout(layout,mesh->getVertexDescription())||!eligible(mesh,material))break;
            unsigned add=0;bool overflow=false;
            for(unsigned g=0;g<mesh->getGroupCount();++g){
                unsigned n=mesh->getGroup(g)->nIndices;
                if(n>60000u-add){overflow=true;break;}add+=n;
            }
            if(overflow||mesh->getVertexCount()>65535u-vertices||
               add>60000u-indices||
               (uint64_t)(vertices+mesh->getVertexCount())*layout.stride>4u*1024u*1024u)break;
            vertices+=mesh->getVertexCount();indices+=add;groups+=mesh->getGroupCount();
        }
        if(end==first||groups<2){++first;continue;}
        std::unique_ptr<Mesh> merged(new Mesh());
        if(!merged->setVertexDescription(layout)){++first;continue;}
        std::unique_ptr<char[]> data(new char[(size_t)vertices*layout.stride]);
        std::unique_ptr<Mesh::PrimitiveGroup> group(new Mesh::PrimitiveGroup());
        group->prim=Mesh::TriList;group->materialIndex=material;group->nIndices=indices;
        group->vitaOwnedIndices.resize(indices);
        unsigned vertexOffset=0,indexOffset=0;
        for(size_t i=first;i<end;++i){
            const auto* mesh=meshes[i];
            std::memcpy(data.get()+(size_t)vertexOffset*layout.stride,mesh->getVertexData(),
                        (size_t)mesh->getVertexCount()*layout.stride);
            for(unsigned g=0;g<mesh->getGroupCount();++g){
                const auto* src=mesh->getGroup(g);
                for(unsigned k=0;k<src->nIndices;++k)
                    group->vitaOwnedIndices[indexOffset++]=vertexOffset+src->indices[k];
            }
            vertexOffset+=mesh->getVertexCount();
        }
        group->indices=group->vitaOwnedIndices.data();
        merged->setVertices(vertices,data.release());
        merged->addGroup(group.get());group.release();
        merged->setName(base->getName());
        for(size_t i=first;i<end;++i)delete meshes[i];
        meshes[first]=merged.release();
        meshes.erase(meshes.begin()+first+1,meshes.begin()+end);
        ++first;
    }
    for(auto* mesh:meshes)afterGroups+=mesh->getGroupCount();
    if(beforeGroups!=afterGroups){
        char msg[160];std::snprintf(msg,sizeof(msg),"MODEL_BATCH meshes_before=%u meshes_after=%u groups_before=%u groups_after=%u",oldMeshes,(unsigned)meshes.size(),beforeGroups,afterGroups);vita::log(msg);
    }
''',1)
    f.write_text(t)

# B19: experiment only. Merge contiguous partitions when their combined
# far/near ratio is small. Never skip a partition containing an orbit/label.
f=root/'src/celengine/render.cpp'
t=f.read_text()
if 'Vita B19 coalesce' not in t:
    anchor='        vector<Annotation>::iterator annotation = depthSortedAnnotations.begin();'
    assert anchor in t
    t=t.replace(anchor,'''        // Vita B19 coalesce: opt-in until visual regression on real hardware.
        if(vita::depthMergeEnabled()&&depthPartitions.size()>1){
            const unsigned before=depthPartitions.size();
            for(unsigned p=1;p<depthPartitions.size();){
                auto& left=depthPartitions[p-1];
                const auto& right=depthPartitions[p];
                const float boundary=std::max(1.0e-9f,std::fabs(left.nearZ));
                if(std::fabs(left.nearZ-right.farZ)<=boundary*1.0e-5f
                   &&right.nearZ<0.0f&&left.farZ/right.nearZ<=64.0f){
                    left.nearZ=right.nearZ;
                    depthPartitions.erase(depthPartitions.begin()+p);
                }else ++p;
            }
            nIntervals=depthPartitions.size();
            for(int p=0;p<nIntervals;++p)depthPartitions[p].index=p;
            if(vita::traceRender()&&before!=(unsigned)nIntervals){
                char msg[96];std::snprintf(msg,sizeof(msg),"DEPTH_MERGE before=%u after=%d",before,nIntervals);vita::log(msg);
            }
        }
'''+anchor,1)
    t='namespace vita { bool depthMergeEnabled(); }\n'+t
    f.write_text(t)

# B19: DDS base level remains the default until hardware mip validation.
# The complete offline mip chain is packaged for opt-in A/B trials.
f=root/'src/celengine/texture.cpp'
t=f.read_text()
if 'Vita B19 mip trial' not in t:
    anchor='    const auto vitaUploadStart=sceKernelGetProcessTimeWide();'
    assert anchor in t
    t=t.replace(anchor,'''    // Vita B19 mip trial: use precomputed levels only when requested.
    if(img->isCompressed()&&img->getMipLevelCount()>1&&!vita::offlineMipsEnabled())mipMode=Texture::NoMipMaps;
'''+anchor,1)
    t='namespace vita { bool offlineMipsEnabled(); }\n'+t
    f.write_text(t)

# B19: literal model texture names may refer to an image converted offline.
# Try the exact requested name first; only fall back to a same-stem format.
f=root/'src/celengine/texmanager.cpp'
t=f.read_text()
if 'Vita B19 literal material fallback' not in t:
    anchor='''    else
    {
        return filename;
    }
}


Texture* TextureInfo::load'''
    assert anchor in t
    t=t.replace(anchor,'''    else
    {
        // Vita B19 literal material fallback
        std::ifstream exact(filename.c_str());
        if(exact.good())return filename;
        const std::string::size_type dot=filename.find_last_of('.');
        if(dot!=std::string::npos){
            const std::string replacement=resolveWildcard(filename.substr(0,dot)+".*");
            if(!replacement.empty())return replacement;
        }
        return filename;
    }
}


Texture* TextureInfo::load''',1)
    f.write_text(t)

# B22: Hubble variants are produced and validated on the host, never
# reassembled on Vita. Original/ceiling only when dedicated benchmark is on.
f=root/'src/celengine/meshmanager.cpp'
t=f.read_text()
if 'Vita B22 offline Hubble' not in t:
    anchor='    string filename(resolvedFilename, 0, uniquifyingSuffixStart);'
    assert anchor in t
    t=t.replace(anchor,anchor+'''
    // Vita B22 offline Hubble
    const bool hubble=filename.size()>=11&&filename.compare(filename.size()-11,11,"hubble.cmod")==0;
    if(hubble){
        const int mode=vita::hubbleModelMode();
        if(mode==1)filename.replace(filename.size()-11,11,"hubble-original.cmod");
        if(mode==2)filename.replace(filename.size()-11,11,"hubble-ceiling.cmod");
        vita::log(mode==1?"HUBBLE_MODEL original":mode==2?"HUBBLE_MODEL ceiling":"HUBBLE_MODEL offline");
    }
''',1)
    anchor='        model->sortMeshes(Model::OpacityComparator());'
    assert anchor in t
    # Do not modify the prevalidated binary grouping or original benchmark.
    t=t.replace(anchor,'        if(!hubble)model->sortMeshes(Model::OpacityComparator());\n        if(hubble){char msg[128];std::snprintf(msg,sizeof(msg),"HUBBLE_GEOMETRY vertices=%u primitives=%u materials=%u",(unsigned)model->getVertexCount(),(unsigned)model->getPrimitiveCount(),(unsigned)model->getMaterialCount());vita::log(msg);}',1)
    t='#include <cstdio>\nnamespace vita { int hubbleModelMode(); void log(const char*); }\n'+t
    f.write_text(t)

# B22: upstream RenderContext already caches material identity and blend.
# Keep material pointer correct for consecutive same-material groups; never
# replace a repeated valid material with the default material.
f=root/'src/celengine/mesh.cpp'
t=f.read_text()
if 'Vita B22 material identity' not in t:
    anchor='        if (materialIndex != lastMaterial && materialIndex < materials.size())'
    assert anchor in t
    t=t.replace(anchor,'        if (materialIndex < materials.size()) // Vita B22 material identity',1)
    f.write_text(t)

# B22: direct static buffer trial for the validated opaque Hubble only.
# Use native vitaGL entry points through platform wrappers, not guessed ARB
# aliases. No mapped-pointer fast path until its layout/lifetime is verified.
f=root/'src/celengine/mesh.h'
t=f.read_text()
if 'vitaStaticBuffers' not in t:
    t=t.replace('        mutable bool vitaIndicesChecked=false;', '''        mutable bool vitaIndicesChecked=false;
        mutable bool vitaUseIBO=false,vitaIBOTried=false,vitaHubbleGroup=false;
        mutable GLuint vitaIBO=0;''',1)
    t=t.replace('    void setName(const std::string&);','    void setName(const std::string&);\n    bool vitaStaticBuffers=false;',1)
    t=t.replace('    mutable GLuint vbObject;', '    mutable GLuint vbObject;\n    mutable GLuint vitaVBO=0;\n    mutable bool vitaVBOTried=false;',1)
    f.write_text(t)
f=root/'src/celengine/mesh.cpp'
t=f.read_text()
if 'Vita B22 static VBO' not in t:
    t='namespace vita { bool uploadModelBuffer(unsigned,unsigned&,const void*,unsigned); void bindModelBuffer(unsigned,unsigned); void deleteModelBuffer(unsigned); }\n'+t
    anchor='    // TODO: probably should free index list; need to sort out'
    assert anchor in t
    t=t.replace(anchor,'    if(vitaIBO)vita::deleteModelBuffer(vitaIBO);\n'+anchor,1)
    anchor='    if (vbObject != 0)\n    {\n        glx::glDeleteBuffersARB'
    assert anchor in t
    t=t.replace(anchor,'    if(vitaVBO)vita::deleteModelBuffer(vitaVBO);\n'+anchor,1)
    anchor='    if (!vbInitialized && isVBOSupported())'
    assert anchor in t
    t=t.replace(anchor,'''    // Vita B22 static VBO: explicit opt-in on Hubble benchmark.
    if(vitaStaticBuffers&&!vitaVBOTried){
        vitaVBOTried=true;
        vita::uploadModelBuffer(GL_ARRAY_BUFFER_ARB,vitaVBO,vertices,nVertices*vertexDesc.stride);
    }
    if (!vitaStaticBuffers && !vbInitialized && isVBOSupported())''',1)
    anchor='    if (vbObject != 0)\n    {\n        glx::glBindBufferARB(GL_ARRAY_BUFFER_ARB, vbObject);\n        rc.setVertexArrays(vertexDesc, NULL);'
    assert anchor in t
    t=t.replace(anchor,'''    if(vitaVBO){
        vita::bindModelBuffer(GL_ARRAY_BUFFER_ARB,vitaVBO);
        rc.setVertexArrays(vertexDesc,NULL);
    }
    else if (vbObject != 0)
    {
        glx::glBindBufferARB(GL_ARRAY_BUFFER_ARB, vbObject);
        rc.setVertexArrays(vertexDesc, NULL);''',1)
    anchor='        rc.drawGroup(**iter);'
    assert anchor in t
    t=t.replace(anchor,'        (*iter)->vitaUseIBO=(vitaVBO!=0);\n'+anchor,1)
    anchor='    if (vbObject != 0)\n        glx::glBindBufferARB(GL_ARRAY_BUFFER_ARB, 0);'
    assert anchor in t
    t=t.replace(anchor,'    if(vitaVBO)vita::bindModelBuffer(GL_ARRAY_BUFFER_ARB,0);\n'+anchor,1)
    f.write_text(t)
f=root/'src/celengine/rendcontext.cpp'
t=f.read_text()
if 'Vita B22 static IBO' not in t:
    anchor='                glDrawElements(GLPrimitiveModes[(int) group.prim],group.nIndices,GL_UNSIGNED_SHORT,group.vitaIndices16.data());'
    # Earlier B19 retains the exact upstream mode expression.
    match=re.search(r'                glDrawElements\(([^,]+),group.nIndices,GL_UNSIGNED_SHORT,group.vitaIndices16.data\(\)\);',t)
    assert match
    t=t.replace(match.group(0),'''                // Vita B22 static IBO
                if(group.vitaUseIBO&&!group.vitaIBOTried){
                    group.vitaIBOTried=true;
                    vita::uploadModelBuffer(GL_ELEMENT_ARRAY_BUFFER_ARB,group.vitaIBO,group.vitaIndices16.data(),group.nIndices*2u);
                }
                if(group.vitaUseIBO&&group.vitaIBO){
                    vita::bindModelBuffer(GL_ELEMENT_ARRAY_BUFFER_ARB,group.vitaIBO);
                    glDrawElements('''+match.group(1)+''',group.nIndices,GL_UNSIGNED_SHORT,NULL);
                    vita::bindModelBuffer(GL_ELEMENT_ARRAY_BUFFER_ARB,0);
                }else glDrawElements('''+match.group(1)+''',group.nIndices,GL_UNSIGNED_SHORT,group.vitaIndices16.data());''',1)
    t='namespace vita { bool uploadModelBuffer(unsigned,unsigned&,const void*,unsigned); void bindModelBuffer(unsigned,unsigned); }\n'+t
    f.write_text(t)
f=root/'src/celengine/meshmanager.cpp'
t=f.read_text()
if 'Vita B22 enable static buffer trial' not in t:
    anchor='        model->determineOpacity();'
    assert anchor in t
    t=t.replace(anchor,'''        // Vita B22 enable static buffer trial only for the offline/ceiling mesh.
        if(hubble){
            unsigned groups=0;
            for(unsigned i=0;model->getMesh(i)!=NULL;++i){
                auto* mesh=model->getMesh(i);
                mesh->vitaStaticBuffers=vita::hubbleModelMode()!=1&&vita::hubbleBufferTrial();
                for(unsigned g=0;g<mesh->getGroupCount();++g){mesh->getGroup(g)->vitaHubbleGroup=true;++groups;}
            }
            char msg[120];std::snprintf(msg,sizeof(msg),"HUBBLE_GROUPS count=%u",groups);vita::log(msg);
        }
'''+anchor,1)
    t='namespace vita { bool hubbleBufferTrial(); }\n'+t
    f.write_text(t)

# B28: bypass the legacy mesh/index submission for the two NASA Voyager
# models. CPU transforms original vertices into camera-relative metre units.
# A normal perspective projection still supplies clipping and depth.
f=root/'src/celengine/render.cpp'
t=f.read_text()
anchor='void Renderer::renderObject(Point3f pos,'
assert t.count(anchor)==1
t=t.replace(anchor,'''// B28 Voyager compatibility renderer. Only used for the imported twins.
namespace vita { void bindModelBuffer(unsigned,unsigned); }
static bool vitaDrawVoyager(Model* model,const Point3f& pos,
                            const Quatf& camera,const Quatf& orientation,
                            float radius,float fov,float aspect,float nearKm,float farKm,
                            const LightingState& ls,bool physical)
{
    if(!model||!model->isNormalized()||radius<=0||nearKm<=0||farKm<=nearKm)return false;
    Quatf c=camera, q=orientation;
    const float cn=c.normalize(),qn=q.normalize();
    if(!std::isfinite(cn)||!std::isfinite(qn)||cn<1e-6f||qn<1e-6f)return false;
    const Mat3f view=(~c).toMatrix3();
    const Mat3f local=q.toMatrix3();
    const float sourceAspect=aspect;
    aspect=960.0f/544.0f;
    const Point3f center=pos*view;
    const float nearM=nearKm*1000.0f,farM=farKm*1000.0f;
    // Explicitly reset buffer bindings, arrays, texture and matrix state.
    // Avoid interleaved/uint16 indices, and large single GXM draw counts.
    const GLenum caps[]={GL_CULL_FACE,GL_LIGHTING,GL_BLEND,GL_TEXTURE_2D,GL_DEPTH_TEST};
    GLboolean oldCaps[5];
    for(unsigned i=0;i<5;++i)oldCaps[i]=glIsEnabled(caps[i]);
    glDisable(GL_CULL_FACE);glDisable(GL_LIGHTING);glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
    vita::bindModelBuffer(GL_ARRAY_BUFFER_ARB,0);
    vita::bindModelBuffer(GL_ELEMENT_ARRAY_BUFFER_ARB,0);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();
    const float focal=1.0f/std::tan(fov*3.14159265358979323846f/360.0f);
    const GLfloat projection[16]={focal/aspect,0,0,0, 0,focal,0,0, 0,0,-(farM+nearM)/(farM-nearM),-1, 0,0,-2*farM*nearM/(farM-nearM),0};
    glLoadMatrixf(projection);
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    glDisableClientState(GL_NORMAL_ARRAY);glDisableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_VERTEX_ARRAY);
    static std::vector<float> positions,uvs,colors,eye;
    unsigned triangles=0,groups=0;
    float lo[3]={1e30f,1e30f,1e30f},hi[3]={-1e30f,-1e30f,-1e30f};
    float elo[3]={1e30f,1e30f,1e30f},ehi[3]={-1e30f,-1e30f,-1e30f};
    float minZ=1e30f,maxZ=-1e30f,minX=1e30f,maxX=-1e30f,minY=1e30f,maxY=-1e30f;
    const float cot=1.0f/std::tan(fov*3.14159265358979323846f/360.0f);
    for(unsigned mi=0;model->getMesh(mi);++mi){
        const Mesh* mesh=model->getMesh(mi);
        const auto& desc=mesh->getVertexDescription();
        const auto& pa=desc.getAttribute(Mesh::Position);
        const auto& ua=desc.getAttribute(Mesh::Texture0);
        const auto& na=desc.getAttribute(Mesh::Normal);
        if(pa.format!=Mesh::Float3||!mesh->getVertexData())continue;
        const auto* data=static_cast<const unsigned char*>(mesh->getVertexData());
        const unsigned nv=mesh->getVertexCount();
        eye.resize(nv*3u);
        for(unsigned j=0;j<nv;++j){
            float p[3];std::memcpy(p,data+j*desc.stride+pa.offset,sizeof(p));
            // Explicit double precision dot products. Check all three source
            // and transformed dimensions, not just the triangle count.
            double world[3]={0,0,0};
            for(unsigned a=0;a<3;++a){
                lo[a]=std::min(lo[a],p[a]);hi[a]=std::max(hi[a],p[a]);
                for(unsigned b=0;b<3;++b)world[a]+=double(p[b])*double(local[b][a])*double(radius);
            }
            for(unsigned a=0;a<3;++a){
                double e=0;for(unsigned b=0;b<3;++b)e+=world[b]*double(view[b][a]);
                const float value=float((e+double(center[a]))*1000.0);
                eye[j*3+a]=value;elo[a]=std::min(elo[a],value);ehi[a]=std::max(ehi[a],value);
            }
            const float z=eye[j*3+2];
            minZ=std::min(minZ,z);maxZ=std::max(maxZ,z);
            if(z<-nearM){
                const float x=eye[j*3]*cot/(-z*aspect),y=eye[j*3+1]*cot/(-z);
                minX=std::min(minX,x);maxX=std::max(maxX,x);minY=std::min(minY,y);maxY=std::max(maxY,y);
            }
        }
        for(unsigned gi=0;gi<mesh->getGroupCount();++gi){
            const auto* group=mesh->getGroup(gi);
            if(!group||group->prim!=Mesh::TriList||!group->indices||group->nIndices%3)continue;
            const auto* mat=model->getMaterial(group->materialIndex);
            Texture* texture=NULL;
            if(mat&&ua.format==Mesh::Float2&&mat->maps[Mesh::DiffuseMap]!=InvalidResource)
                texture=GetTextureManager()->find(mat->maps[Mesh::DiffuseMap]);
            if(texture){glEnable(GL_TEXTURE_2D);texture->bind();glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);glEnableClientState(GL_TEXTURE_COORD_ARRAY);}
            else{glDisable(GL_TEXTURE_2D);glDisableClientState(GL_TEXTURE_COORD_ARRAY);}
            const float cr=mat?mat->diffuse.red():0.8f,cg=mat?mat->diffuse.green():0.8f,cb=mat?mat->diffuse.blue():0.8f;
            // Preserve original albedo and normals; the inspection path is
            // deliberately exposure-compensated rather than photometric.
            glEnableClientState(GL_COLOR_ARRAY);
            for(unsigned offset=0;offset<group->nIndices;){
                const unsigned count=std::min(1536u,group->nIndices-offset);
                positions.resize(count*3u);uvs.resize(count*2u);colors.resize(count*4u);
                bool valid=true;
                for(unsigned k=0;k<count;++k){
                    const unsigned j=group->indices[offset+k];
                    if(j>=nv){valid=false;break;}
                    std::memcpy(positions.data()+k*3,eye.data()+j*3,3*sizeof(float));
                    if(texture)std::memcpy(uvs.data()+k*2,data+j*desc.stride+ua.offset,2*sizeof(float));
                    float shade=1.0f;
                    if(na.format==Mesh::Float3&&ls.nLights>0){
                        float norm[3];std::memcpy(norm,data+j*desc.stride+na.offset,sizeof(norm));
                        const auto& d=ls.lights[0].direction_obj;
                        const float diffuse=std::max(0.0f,norm[0]*d.x+norm[1]*d.y+norm[2]*d.z);
                        shade=physical?0.1f+0.9f*diffuse:0.45f+0.55f*diffuse;
                    }
                    colors[k*4]=cr*shade;colors[k*4+1]=cg*shade;colors[k*4+2]=cb*shade;colors[k*4+3]=1.0f;
                }
                if(valid){
                    glVertexPointer(3,GL_FLOAT,0,positions.data());
                    glColorPointer(4,GL_FLOAT,0,colors.data());
                    if(texture)glTexCoordPointer(2,GL_FLOAT,0,uvs.data());
                    glDrawArrays(GL_TRIANGLES,0,count);
                    triangles+=count/3;
                }
                offset+=count;
            }
            ++groups;
        }
    }
    glDisableClientState(GL_VERTEX_ARRAY);glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);glDisableClientState(GL_NORMAL_ARRAY);
    glColor4f(1,1,1,1);
    glMatrixMode(GL_MODELVIEW);glPopMatrix();
    glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);
    for(unsigned i=0;i<5;++i)if(oldCaps[i])glEnable(caps[i]);else glDisable(caps[i]);
    if(vita::traceRender()){
        char bounds[300];std::snprintf(bounds,sizeof(bounds),"VOYAGER_BOUNDS source=%.6f,%.6f,%.6f eye_m=%.6f,%.6f,%.6f camera_norm=%.6f body_norm=%.6f det=%.6f,%.6f aspect=%.6f fixed=%.6f fov=%.6f",hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2],ehi[0]-elo[0],ehi[1]-elo[1],ehi[2]-elo[2],cn,qn,view.determinant(),local.determinant(),sourceAspect,aspect,fov);vita::log(bounds);
        char msg[250];std::snprintf(msg,sizeof(msg),"VOYAGER_CPU_DRAW triangles=%u groups=%u center_m=%.4f,%.4f,%.4f z_m=%.4f..%.4f ndc_x=%.4f..%.4f ndc_y=%.4f..%.4f",triangles,groups,center.x*1000,center.y*1000,center.z*1000,minZ,maxZ,minX,maxX,minY,maxY);vita::log(msg);
    }
    vita::glCheckpoint("voyager_cpu_draw");
    return triangles>0;
}

'''+anchor,1)
anchor='''        renderObject(pos, distance, now,
                     cameraOrientation, nearPlaneDistance, farPlaneDistance,
                     rp, lights);'''
assert t.count(anchor)==1
t=t.replace(anchor,'''        const bool voyagerNear = geometry && rp.geometry!=InvalidResource &&
            distance<1.0f && (body.getName()=="Voyager 1" || body.getName()=="Voyager 2");
        if(!voyagerNear||!vitaDrawVoyager(static_cast<Model*>(geometry),pos,
            cameraOrientation,rp.orientation,rp.radius,fov,
            (float)windowWidth/(float)windowHeight,nearPlaneDistance,farPlaneDistance,
            lights,(rp.surface->appearanceFlags&Surface::Emissive)==0)){
'''+anchor+'''
        }''',1)
f.write_text(t)

# B14 engine HUD translation.
f=root/'src/celutil/util.h'
t=f.read_text()
anchor='#define _(string) gettext (string)'
assert anchor in t
t=t.replace(anchor,'const char* vitaTranslate(const char*);\n#define _(string) vitaTranslate (string)',1)
f.write_text(t)

sources = []
for directory, variable in [
    ('celutil','libcelutil_a_SOURCES'), ('celmath','libcelmath_a_SOURCES'),
    ('cel3ds','libcel3ds_a_SOURCES'), ('celtxf','libceltxf_a_SOURCES'),
    ('celengine','libcelengine_a_SOURCES'), ('celengine','SCRIPT_OBJ_SOURCES'), ('celestia','COMMONSOURCES'), ('celestia','CELXSOURCES')]:
    folder = root/'src'/directory
    lines = (folder/'Makefile.am').read_text().replace('\\\n',' ')
    match = re.search(r'^'+variable+r'\s*=\s*(.*)$',lines,re.M)
    if not match: raise SystemExit('Missing source list: '+variable)
    for name in re.findall(r'[\w.-]+\.cpp',match.group(1)):
        file = folder/name
        if not file.exists(): raise SystemExit('Missing '+str(file))
        sources.append(file)
(out/'sources.cmake').write_text('set(CELESTIA_SOURCES\n'+''.join('  "'+str(f)+'"\n' for f in sources)+')\n')
print('Prepared',len(sources),'original engine translation units')

# GFX1: isolate original opaque day map from legacy automatic mip generation.
f=root/'src/celengine/texture.cpp'
t=f.read_text()
if 'Vita GFX1 day upload' not in t:
    a='    const auto vitaUploadStart=sceKernelGetProcessTimeWide();'
    assert a in t
    t=t.replace(a,'''    // Vita GFX1 day upload
    if(filename.find("earth-vita-day.png")!=string::npos){
        mipMode=Texture::NoMipMaps;
        vita::log("GFX1 Earth base-level upload; mipmaps disabled");
    }
'''+a,1)
    f.write_text(t)
f=root/'src/celengine/render.cpp'
t=f.read_text()
if 'Vita GFX1 explicit base state' not in t:
    t='namespace vita { void resetPlanetTextureUnit(); }\n'+t
    i=t.index('static void renderSphereDefault(')
    a=t.index('    if (lit)',i)
    t=t[:a]+'''    // Vita GFX1 explicit base state
    vita::resetPlanetTextureUnit();
    glDisable(GL_BLEND);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
'''+t[a:]
    f.write_text(t)


# PERF60: retain the GFX2 packed streams and explicit triangles, but generate
# directly into fixed storage, parallelize large independent row ranges and
# reuse immutable triangle topology instead of one submission per row.
f=root/'src/celengine/lodspheremesh.cpp'
t=f.read_text()
if 'Vita GFX2 packed sphere' not in t:
    t='#include "sphere_packed.h"\n#include <cstdio>\nnamespace vita { void bindModelBuffer(unsigned,unsigned); void log(const char*); bool parallelStarJobs(void(*)(void*,unsigned),void*,unsigned,bool(*)(void*,unsigned)); }\n'+t
    anchor='    GLsizei stride = (GLsizei) (vertexSize * sizeof(float));'
    assert t.count(anchor)==1
    t=t.replace(anchor,'''    // Vita GFX2 packed sphere / PERF60
    const bool packed = !useVertexBuffers && nTexturesUsed<=1 &&
                        (ri.attributes & Tangents)==0;
    if (!useVertexBuffers)
    {
        vita::bindModelBuffer(GL_ARRAY_BUFFER_ARB,0);
        vita::bindModelBuffer(GL_ELEMENT_ARRAY_BUFFER_ARB,0);
        glDisableClientState(GL_COLOR_ARRAY);
    }
'''+anchor,1)
    a='    glVertexPointer(3, GL_FLOAT, stride, vertexBase + 0);'
    b='    // assert(ri.step >= minStep);'
    i=t.index(a); j=t.index(b,i)
    t=t[:i]+'    if (!packed) {\n'+t[i:j]+'    }\n\n'+t[j:]
    a='    int vindex = 0;\n    for (int phi = phi0; phi <= phi1; phi += ri.step)'
    assert t.count(a)==1
    t=t.replace(a,'''    if (packed && ri.step>0 && phiExtent>=ri.step && thetaExtent>=ri.step &&
        phiExtent%ri.step==0 && thetaExtent%ri.step==0)
    {
        const unsigned rings=phiExtent/ri.step,slices=thetaExtent/ri.step;
        const unsigned count=(rings+1)*(slices+1);
        if(rings<=vita::SphereMaxRings && slices<=vita::SphereMaxSlices &&
           count<=(unsigned)maxVertices)
        {
            static float xyz[vita::SphereMaxVertices*3], uv[vita::SphereMaxVertices*2];
            struct Topology { unsigned rings,slices,count; uint16_t idx[vita::SphereMaxIndices]; };
            static Topology cache[4]={};
            static unsigned nextSlot=0;
            unsigned slot=4;
            for(unsigned k=0;k<4;++k)
                if(cache[k].rings==rings&&cache[k].slices==slices){slot=k;break;}
            if(slot==4)slot=nextSlot++%4u;
            auto& topo=cache[slot];
            if(topo.rings!=rings||topo.slices!=slices){
                topo.count=vita::sphereTriangleIndices(rings,slices,topo.idx,vita::SphereMaxIndices);
                topo.rings=rings;topo.slices=slices;
            }
            if(!topo.count)return;
            vita::SphereRows p={cosPhi,sinPhi,cosTheta,sinTheta,xyz,nTexturesUsed?uv:nullptr,
                phi0,theta0,ri.step,rings,slices,4,
                nTexturesUsed?u0[0]:0.f,nTexturesUsed?v0[0]:0.f,
                nTexturesUsed?du[0]:0.f,nTexturesUsed?dv[0]:0.f};
            const unsigned jobs=(rings+4)/4;
            const bool parallel=count>=2048 && jobs>=8 &&
                vita::parallelStarJobs(vita::sphereRowsTask,&p,jobs,nullptr);
            if(!parallel)for(unsigned k=0;k<jobs;++k)vita::sphereRowsTask(&p,k);
            glVertexPointer(3,GL_FLOAT,0,xyz);
            if(ri.attributes&Normals)glNormalPointer(GL_FLOAT,0,xyz);
            if(nTexturesUsed)glTexCoordPointer(2,GL_FLOAT,0,uv);
            // Bounded explicit triangle batches (no strips or degenerates).
            unsigned draws=0;
            for(unsigned k=0;k<topo.count;k+=12288){
                const unsigned n=std::min(12288u,topo.count-k);
                glDrawElements(GL_TRIANGLES,(GLsizei)n,GL_UNSIGNED_SHORT,topo.idx+k);
                ++draws;
            }
            static unsigned patches=0,workers=0,drawCalls=0,oldRows=0;
            ++patches;workers+=parallel;drawCalls+=draws;oldRows+=rings;
            if(patches==1||patches%240==0){
                char msg[192];
                std::snprintf(msg,sizeof(msg),"GFX2_SPHERE packed=1 patches=%u vertices=%u rows=%u",patches,count,rings);
                vita::log(msg);
                std::snprintf(msg,sizeof(msg),"PERF60_SPHERE patches=%u parallel=%u draws=%u old_rows=%u",patches,workers,drawCalls,oldRows);
                vita::log(msg);
                workers=drawCalls=oldRows=0;
            }
            return;
        }
    }
    if(packed) {
        // Unusual upstream layout: restore original client pointers.
        glVertexPointer(3,GL_FLOAT,stride,vertexBase);
        if(ri.attributes&Normals)glNormalPointer(GL_FLOAT,stride,vertexBase);
        if(nTexturesUsed)glTexCoordPointer(2,GL_FLOAT,stride,vertexBase+texCoordOffset);
    }
'''+a,1)
    a='''    for (int i = 0; i < nRings; i++)
    {
        glDrawElements(GL_QUAD_STRIP,
                       (nSlices + 1) * 2,
                       GL_UNSIGNED_SHORT,
                       indexBase + (nSlices + 1) * 2 * i);
    }'''
    assert t.count(a)==1
    t=t.replace(a,a.replace('GL_QUAD_STRIP','GL_TRIANGLE_STRIP'),1)
    f.write_text(t)
