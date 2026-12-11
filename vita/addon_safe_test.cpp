#include "addon_safe.h"
#include <cassert>
#include <iostream>
int main(){
    using namespace vita;
    const std::string id="30E73592-5BDC-DD74-34C2-711AE3AC0E41";
    assert(addonIdValid(id));assert(addonIdFrom("https://celestia.mobi/resources/item/"+id)==id);
    assert(addonIdFrom("celaddon://"+id)==id);assert(!addonIdValid("../etc"));assert(addonIdFrom("https://celestia.mobi.evil.test/"+id).empty());assert(addonIdFrom("http://celestia.mobi/resources/item/"+id).empty());
    assert(addonPathValid("models/test.cmod"));assert(!addonPathValid("../file"));assert(!addonPathValid("a/../b"));
    assert(!addonPathValid("ux0:data/file"));assert(!addonPathValid("a\\b"));assert(!addonPathValid("/file"));
    assert(addonFileAllowed("test.SSC"));assert(!addonFileAllowed("test.celx"));assert(!addonFileAllowed("eboot.bin"));
    std::cout<<"PASS add-on ZIP path and extension guards\n";
}
