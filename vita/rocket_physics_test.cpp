// SPDX-License-Identifier: GPL-2.0-or-later
#include "rocket_physics.h"
#include <cassert>
#include <cstdio>
using namespace vita::flight;
int main(){
    BodySample b[2];b[0].valid=true;b[0].solid=true;b[0].radius=1737.4;b[0].mu=4902.8;
    State s;s.pos=V(b[0].radius+100,0,0);double v=std::sqrt(b[0].mu/s.pos.norm());s.vel=V(0,v,0);
    double initial=s.pos.norm();
    for(int i=0;i<60000;++i)step(s,profile(0),b,1,V(),.05);
    assert(s.status==Flying&&std::abs(s.pos.norm()-initial)<2);
    s=State();s.pos=V(b[0].radius+.03,0,0);s.vel=V(-.004,0,0);b[0].mu=0;
    for(int i=0;i<200;++i)step(s,profile(0),b,1,V(),.05);
    assert(s.status==Landed);
    step(s,profile(0),b,1,V(1,0,0),.05);assert(s.status==Flying&&s.mass<1);
    s=State();s.pos=V(b[0].radius+1,0,0);s.vel=V(-100,0,0);
    step(s,profile(0),b,1,V(),.05);assert(s.status==Crashed);
    s=State();b[0].solid=false;s.pos=V(b[0].radius+.011,0,0);s.vel=V(-.004,0,0);
    for(int i=0;i<20;++i)step(s,profile(0),b,1,V(),.05);assert(s.status==Crashed);
    b[1].valid=true;b[1].center=V(1000000,0,0);b[1].radius=100;
    s=State();s.status=Warp;assert(warpStep(s,profile(6),b[1],.03));
    assert(s.status==Flying&&std::abs((s.pos-b[1].center).norm()-125)<1e-6);
    s=State();s.status=Warp;assert(!warpStep(s,profile(0),b[1],.03));
    s=State();s.mass=profile(0).dryFraction;s.pos=V(10000,0,0);
    step(s,profile(0),b,0,V(1,0,0),.05);assert(s.vel.norm()==0);
    std::puts("ROCKET_PHYSICS PASS orbit landing takeoff swept collision gas giant warp fuel");
}
