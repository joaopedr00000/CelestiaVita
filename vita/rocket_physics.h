// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
namespace vita { namespace flight {
// All distances km, time seconds, velocity km/s, mu km^3/s^2.
// Pure CPU simulation, deliberately independent of GL and VitaSDK.
struct V {
    double x,y,z;
    V(double a=0,double b=0,double c=0):x(a),y(b),z(c){}
    V operator+(V b)const{return V(x+b.x,y+b.y,z+b.z);}
    V operator-(V b)const{return V(x-b.x,y-b.y,z-b.z);}
    V operator*(double a)const{return V(x*a,y*a,z*a);}
    double dot(V b)const{return x*b.x+y*b.y+z*b.z;}
    double norm()const{return std::sqrt(dot(*this));}
    V unit()const{double n=norm();return n>1e-12?(*this)*(1/n):V();}
};
struct BodySample {
    V center,velocity;
    double radius=0,mu=0,density=0,scale=1;
    bool solid=false,valid=false;
};
struct Profile {
    const char* name;
    double fullAccel,dryFraction,isp,warpC;
};
// Gameplay approximations, not certified launch vehicle or stage models.
inline Profile profile(unsigned n){
    static const Profile p[]={
        {"Saturn V (approx.)",.0115,.12,300,0},
        {"Falcon 9 (approx.)",.014,.10,310,0},
        {"Starship (approx.)",.0145,.14,340,0},
        {"Apollo LM (approx.)",.0032,.45,310,0},
        {"Millennium Falcon (fiction)",.15,.25,0,1000},
        {"X-wing (fiction)",.25,.25,0,3000},
        {"Warp explorer (fiction)",.35,.25,0,10000},
        {"USS Voyager (fiction)",.30,.25,0,8000},
        {"Orion III (fiction)",.025,.30,0,10},
        {"B-Wing (fiction)",.20,.25,0,1500},
        {"Imperial Shuttle (fiction)",.18,.25,0,1800},
        {"Venator (fiction)",.07,.25,0,2500},
        {"Nebulon-B (fiction)",.06,.25,0,1200},
        {"Corvette CR90 (fiction)",.12,.25,0,2200},
        {"Space Shuttle (approx.)",.017,.18,350,0},
        {"Orion Artemis (approx.)",.0015,.50,316,0},
        {"Dragon 1 (approx.)",.003,.55,300,0},
        {"Saturn S-IVB (approx.)",.010,.13,421,0}
    };
    return p[std::min(n,17u)];
}
enum Status {Flying,Landed,Crashed,Warp};
struct State {
    V pos,vel,normal;
    double mass=1,throttle=1;
    Status status=Flying;
    unsigned contact=0;
};
inline unsigned nearest(const State& s,const BodySample* b,unsigned n){
    unsigned k=n;double alt=1e300;
    for(unsigned i=0;i<n;++i)if(b[i].valid){
        double d=(s.pos-b[i].center).norm()-b[i].radius;
        if(d<alt){alt=d;k=i;}
    }
    return k;
}
inline V gravity(V pos,const BodySample* b,unsigned n){
    V a;
    for(unsigned i=0;i<n;++i)if(b[i].valid&&b[i].mu>0){
        V d=b[i].center-pos;double r=std::max(d.norm(),b[i].radius);
        if(r>0)a=a+d*(b[i].mu/(r*r*r));
    }
    return a;
}
// Segment/sphere collision, including a body moving during the step.
inline bool intersects(V a,V b,double r,double& hit){
    V d=b-a;double A=d.dot(d),B=a.dot(d),C=a.dot(a)-r*r;
    if(C<=0){hit=0;return true;}
    if(A<=1e-24||B>=0)return false;
    double disc=B*B-A*C;if(disc<0)return false;
    double q=-B+std::sqrt(disc);
    if(q<=0)return false;
    hit=C/q;return hit>=0&&hit<=1;
}
inline void step(State& s,const Profile& p,BodySample* b,unsigned n,V command,double dt){
    if(!(dt>0&&dt<=.1)||s.status==Warp)return;
    if(s.status==Crashed){if(s.contact<n&&b[s.contact].valid){
        s.pos=b[s.contact].center+b[s.contact].velocity*dt+s.normal*(b[s.contact].radius+.02);
        s.vel=b[s.contact].velocity;
    }return;}
    if(s.status==Landed){
        if(s.contact>=n||!b[s.contact].valid){s.status=Flying;}
        else{
            const auto& body=b[s.contact];
            s.pos=body.center+s.normal*(body.radius+.02);s.vel=body.velocity;
            double lift=command.dot(s.normal)*p.fullAccel*s.throttle/std::max(s.mass,p.dryFraction);
            if((p.warpC>0||s.mass>p.dryFraction)&&lift>body.mu/(body.radius*body.radius)){
                s.status=Flying;
            }else{s.pos=s.pos+body.velocity*dt;return;}
        }
    }
    V a=gravity(s.pos,b,n);
    unsigned near=nearest(s,b,n);
    if(near<n&&b[near].density>0){
        const auto& body=b[near];
        const double h=std::max(0.0,(s.pos-body.center).norm()-body.radius);
        if(h<body.scale*20){
            V rel=s.vel-body.velocity;double speed=rel.norm();
            // Approximate drag: 350 kg/m^2 ballistic coefficient, bounded per step.
            double rho=body.density*std::exp(-h/body.scale);
            double drag=std::min(speed/dt,.5*rho*speed*speed*1000.0/350.0);
            a=a-rel.unit()*drag;
        }
    }
    double power=std::min(1.0,command.norm())*s.throttle;
    if(power>0&&(p.warpC>0||s.mass>p.dryFraction)){
        if(p.warpC==0){
            double flow=p.fullAccel/(p.isp*.00980665);
            power=std::min(power,(s.mass-p.dryFraction)/(flow*dt));
            s.mass=std::max(p.dryFraction,s.mass-flow*power*dt);
        }
        a=a+command.unit()*(p.fullAccel*power/std::max(s.mass,p.dryFraction));
    }
    V old=s.pos; s.vel=s.vel+a*dt; V next=old+s.vel*dt;
    unsigned contact=n;double first=2;
    for(unsigned i=0;i<n;++i)if(b[i].valid){
        double hit;
        if(intersects(old-b[i].center,next-b[i].center-b[i].velocity*dt,b[i].radius+.01,hit)&&hit<first){
            first=hit;contact=i;
        }
    }
    if(contact<n){
        const auto& body=b[contact];
        V center=body.center+body.velocity*(first*dt);
        s.normal=(old+(next-old)*first-center).unit();
        if(s.normal.norm()<.5)s.normal=V(0,1,0);
        V rel=s.vel-body.velocity;
        s.status=body.solid&&rel.norm()<=.010?Landed:Crashed;
        s.contact=contact;s.pos=body.center+body.velocity*dt+s.normal*(body.radius+.02);s.vel=body.velocity;
    }else s.pos=next;
}
inline bool warpStep(State& s,const Profile& p,const BodySample& dest,double dt){
    if(!dest.valid||p.warpC<=0||dt<=0)return false;
    V delta=dest.center-s.pos;double d=delta.norm();
    double arrival=std::max(10.0,dest.radius*1.25);
    double travel=std::max(0.0,d-arrival),stride=p.warpC*299792.458*dt;
    if(travel<=stride){
        if(d>arrival)s.pos=s.pos+delta.unit()*travel;
        else if(d<arrival)s.pos=dest.center+(d>1e-9?delta.unit()*(-1):V(0,1,0))*arrival;
        s.vel=dest.velocity;s.status=Flying;return true;
    }
    s.pos=s.pos+delta.unit()*stride;s.vel=delta.unit()*(p.warpC*299792.458);return false;
}
}} // namespace vita::flight
