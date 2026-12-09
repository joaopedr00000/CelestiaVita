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
namespace vita { bool parallelStarJobs(void(*)(void*,unsigned),void*,unsigned); void log(const char*); }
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
};
void vitaStarTask(void* ctx,unsigned i) {
    VitaStarQuery& q=*static_cast<VitaStarQuery*>(ctx);
    const VitaStarJob& job=q.jobs[i];
    VitaStarCollector& out=q.result[i];
    if(job.subtree) {
        job.subtree->processVisibleObjects(out,q.position,q.planes,q.limit,job.scale);
    } else {
        for(unsigned j=0;j<job.count;++j) {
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
    static unsigned queries=0;
    if(scale==10000000.0f&&!q.reference&&compatible)
    {
        q.position=obsPosition;q.planes=frustumPlanes;q.limit=limitingFactor;
        q.jobs.clear();
        std::function<void(const StarOctree*,float,unsigned)> plan;
        plan=[&](const StarOctree* node,float extent,unsigned depth){
            for(unsigned i=0;i<5;++i){
                const Planef& plane=frustumPlanes[i];
                float r=extent*(abs(plane.normal.x)+abs(plane.normal.y)+abs(plane.normal.z));
                if(plane.normal*Vec3f(node->cellCenterPos.x,node->cellCenterPos.y,node->cellCenterPos.z)-plane.d < -r)return;
            }
            // Beyond the coarse upper levels, dispatch complete branches.
            // Leaf arrays are still split so a dense leaf cannot monopolize one core.
            if(depth>=14&&node->_children!=NULL&&node->nObjects<=256){
                q.jobs.push_back(VitaStarJob{node,NULL,0,extent,0});return;
            }
            const float minDistance=(obsPosition-node->cellCenterPos).length()-extent*StarOctree::SQRT3;
            const float dimmest=minDistance>0?astro::appToAbsMag(limitingFactor,minDistance):1000;
            for(unsigned i=0;i<node->nObjects;i+=256){
                const unsigned count=std::min(256u,node->nObjects-i);
                q.jobs.push_back(VitaStarJob{NULL,node->_firstObject+i,count,extent,dimmest});
            }
            if(node->_children!=NULL&&(minDistance<=0||astro::absToAppMag(node->exclusionFactor,minDistance)<=limitingFactor))
                for(unsigned i=0;i<8;++i)plan(node->_children[i],extent*0.5f,depth+1);
        };
        plan(this,scale,0);
        // Avoid scheduling more work than the query actually contains.
        if(q.jobs.size()>=4)
        {
            if(q.result.size()<q.jobs.size())q.result.resize(q.jobs.size());
            for(unsigned i=0;i<q.jobs.size();++i)q.result[i].hits.clear();
            if(vita::parallelStarJobs(vitaStarTask,&q,(unsigned)q.jobs.size()))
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
                    unsigned hits=0,records=0,branches=0;
                    for(unsigned i=0;i<q.jobs.size();++i){
                        records+=q.jobs[i].count;
                        branches+=q.jobs[i].subtree!=NULL;
                        for(const auto& hit:q.result[i].hits){processor.process(*hit.star,hit.distance,hit.mag);++hits;}
                    }
                    if(queries==1||queries%120==0){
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
    s='#include <cstdio>\nnamespace vita { void glCheckpoint(const char*); bool traceRender(); void log(const char*); }\n'+s
    anchor='    // Translate the camera before rendering the stars'
    assert anchor in s
    s=s.replace(anchor,'    vita::glCheckpoint("deep_sky"); // Vita B06 render checkpoints\n'+anchor,1)
    anchor='    glTranslatef(-observerPosLY.x, -observerPosLY.y, -observerPosLY.z);'
    assert anchor in s
    s=s.replace(anchor,'    vita::glCheckpoint("stars");\n'+anchor,1)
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
    s=s.replace(anchor,anchor+'\n        vita::glCheckpoint("planet_depth_pass");',1)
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
