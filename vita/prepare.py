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
    s = re.sub(r'^([ \t]*)(glTexGeni|glTexGenfv|glLightModeli|glTexParameterfv)\([^\n]*\);[ \t]*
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
, r'\1/* Vita: unavailable legacy operation, feature disabled. */', s, flags=re.M)
    render.write_text(s)
for relative in ('src/celengine/renderglsl.cpp','src/celengine/texture.cpp'):
    file = root/relative
    s = file.read_text()
    if relative.endswith('texture.cpp') and 'Vita: no texture query' not in s:
        anchor = 'static bool testMaxLevel()\n{'
        start = s.index(anchor)
        end = s.index('\n}', start)+2
        s = s[:start] + anchor + '\n    return false; // Vita: no texture query\n}' + s[end:]
    s = re.sub(r'^([ \t]*)glTexParameterfv\([^\n]*\);[ \t]*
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
, r'\1/* Vita: custom texture border color unavailable. */', s, flags=re.M)
    file.write_text(s)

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
