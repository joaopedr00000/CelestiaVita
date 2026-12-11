#include "online_catalog.h"
#include <cassert>
#include <iostream>
int main(){
    using namespace vita;
    const std::string source=R"SSC(# SPDX-FileCopyrightText: 2019-2026 Thomas W. Tarrants
# SPDX-License-Identifier: CC-BY-4.0
"109 Psc b:b" "HIP 8159"
{
 Class "planet"
 Radius 69663
 EllipticalOrbit
 {
  Epoch 2455805
  Period 2.9446
  SemiMajorAxis 2.143
  Eccentricity 0.1035
  Inclination 48.31794
  AscendingNode 357.95214
  ArgOfPericenter 239.12457
 }
}
"Invalid b:b" "HIP 123"
{
 Class "planet"
 Radius 5
 EllipticalOrbit
 {
  Period 1
  SemiMajorAxis 1
  Eccentricity 1.5
 }
}
)SSC";
    auto planets=compatibleExoplanets(source,{"109 psc b","invalid b"});
    assert(planets.size()==1&&planets[0].name=="109 Psc b"&&planets[0].host=="HIP 8159"&&planets[0].mean==0&&planets[0].radius==69663);
    auto s=exoplanetSSC(planets[0]);assert(s.find("CC-BY-4.0")!=std::string::npos&&s.find("SemiMajorAxis 2.143")!=std::string::npos);
    assert(compatibleExoplanets(source,{"not found"}).empty());
    assert(compatibleExoplanets(source.substr(120),{"109 psc b"}).empty());
    std::cout<<"PASS compatible exoplanet SSC parsing and attribution\n";
}
