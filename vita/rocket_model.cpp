// SPDX-License-Identifier: GPL-2.0-or-later
// Keep desktop-compatible engine GL declarations separate from vitaGL.h.
// The existing native platform bridge owns buffer binding and diagnostics.
#include "platform.h"
#include <celengine/meshmanager.h>
#include <celengine/texmanager.h>
#include <celengine/texture.h>
#include <GL/gl.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>
namespace vita {
void bindModelBuffer(unsigned target,unsigned id);
namespace {
struct RocketBatch {
    std::vector<float> xyz,uv;
    ResourceHandle tex=-1;
    float r=.72f,g=.76f,b=.8f;
};
std::vector<RocketBatch> rocketBatches;
}
bool rocketModelReady(){return !rocketBatches.empty();}
void clearRocketModel(){std::vector<RocketBatch>().swap(rocketBatches);}
// Original low-poly emergency representation. This is NOT the third-party
// artwork; it lets the player see and fly offline even if a download fails.
void loadRocketFallback(unsigned profile){
    clearRocketModel();
    RocketBatch hull;hull.r=.78f;hull.g=.80f;hull.b=.84f;
    RocketBatch accent;accent.r=.22f;accent.g=.29f;accent.b=.36f;
    auto tri=[](RocketBatch& b,float ax,float ay,float az,float bx,float by,float bz,float cx,float cy,float cz){
        const float v[]={ax,ay,az,bx,by,bz,cx,cy,cz};b.xyz.insert(b.xyz.end(),v,v+9);
    };
    auto tube=[&](float z0,float z1,float r0,float r1,RocketBatch& b){
        for(unsigned k=0;k<12;++k){
            float a=k*6.2831853f/12,c=(k+1)*6.2831853f/12;
            float x=std::cos(a),y=std::sin(a),X=std::cos(c),Y=std::sin(c);
            tri(b,r0*x,r0*y,z0,r1*x,r1*y,z1,r1*X,r1*Y,z1);
            tri(b,r0*x,r0*y,z0,r1*X,r1*Y,z1,r0*X,r0*Y,z0);
        }
    };
    bool fictional=(profile>=4&&profile<=13);
    if(fictional){
        const float width=(profile==4||profile==7||profile==11||profile==12)?0.9f:0.62f;
        tube(-.75f,.45f,.23f,.26f,hull);tube(.45f,.95f,.26f,0,hull);
        for(float sign:{-1.f,1.f}){
            tri(accent,0,.06f,.4f,sign*width,.02f,-.55f,0,.06f,-.7f);
            tri(hull,0,-.06f,.4f,0,-.06f,-.7f,sign*width,.02f,-.55f);
        }
    }else{
        float radius=(profile==3||profile==15||profile==16)?.32f:.20f;
        tube(-.85f,.54f,radius,radius,hull);tube(.54f,.96f,radius,0,hull);
        tube(-.98f,-.85f,radius*.8f,radius,accent);
        for(unsigned k=0;k<4;++k){
            float a=k*1.5707963f,x=std::cos(a),y=std::sin(a);
            tri(accent,radius*x,radius*y,-.35f,.48f*x,.48f*y,-.85f,radius*x,radius*y,-.85f);
        }
    }
    if(!hull.xyz.empty())rocketBatches.push_back(std::move(hull));
    if(!accent.xyz.empty())rocketBatches.push_back(std::move(accent));
    log(("ROCKET fallback original low-poly profile="+std::to_string(profile)).c_str());
}
bool loadRocketModel(const std::string& root,const std::string& file){
    clearRocketModel();
    // Use original 1.6.4 loaders and the selected add-on's own texture search path.
    // Direct ownership avoids keeping every flown model resident in the global manager.
    try {
        GeometryInfo info(file,root);
        std::unique_ptr<Geometry> geometry(info.load(info.resolve("models")));
        Model* model=dynamic_cast<Model*>(geometry.get());if(!model){log(("ROCKET loader rejected "+file).c_str());return false;}
        unsigned total=0;
        for(unsigned m=0;auto* mesh=model->getMesh(m);++m){
            const auto& vd=mesh->getVertexDescription();const auto& pos=vd.getAttribute(Mesh::Position);
            const auto& uv=vd.getAttribute(Mesh::Texture0);
            if(pos.format!=Mesh::Float3||vd.stride<pos.offset+12)continue;
            const bool textured=uv.format==Mesh::Float2&&vd.stride>=uv.offset+8;
            auto* raw=static_cast<const unsigned char*>(mesh->getVertexData());if(!raw)continue;
            for(unsigned g=0;g<mesh->getGroupCount();++g){
                auto* group=mesh->getGroup(g);if(!group||!group->indices)continue;
                if(group->prim!=Mesh::TriList&&group->prim!=Mesh::TriStrip&&group->prim!=Mesh::TriFan)continue;
                RocketBatch batch;
                if(group->materialIndex<model->getMaterialCount()){
                    auto* mat=model->getMaterial(group->materialIndex);
                    if(mat&&textured)batch.tex=mat->maps[Mesh::DiffuseMap];
                }
                unsigned triangles=group->prim==Mesh::TriList?group->nIndices/3:(group->nIndices>=3?group->nIndices-2:0);
                for(unsigned t=0;t<triangles;++t){
                    if(total>=120000){clearRocketModel();log("ROCKET model exceeds 120k triangle budget");return false;}
                    unsigned ia,ib,ic;
                    if(group->prim==Mesh::TriList){ia=t*3;ib=ia+1;ic=ia+2;}
                    else if(group->prim==Mesh::TriFan){ia=0;ib=t+1;ic=t+2;}
                    else{ia=t;ib=t+1;ic=t+2;if(t&1)std::swap(ia,ib);}
                    unsigned idx[]={group->indices[ia],group->indices[ib],group->indices[ic]};
                    if(idx[0]>=mesh->getVertexCount()||idx[1]>=mesh->getVertexCount()||idx[2]>=mesh->getVertexCount())continue;
                    float p[3][3],q[3][2]={};bool finite=true;
                    for(unsigned k=0;k<3;++k){
                        const auto* vertex=raw+size_t(idx[k])*vd.stride;std::memcpy(p[k],vertex+pos.offset,12);
                        if(textured)std::memcpy(q[k],vertex+uv.offset,8);
                        for(float x:p[k])if(!std::isfinite(x))finite=false;
                        for(float x:q[k])if(!std::isfinite(x))finite=false;
                    }
                    if(!finite)continue;
                    for(unsigned k=0;k<3;++k){batch.xyz.insert(batch.xyz.end(),p[k],p[k]+3);batch.uv.insert(batch.uv.end(),q[k],q[k]+2);}
                    ++total;
                    if(batch.xyz.size()>=9*1024){RocketBatch next;next.tex=batch.tex;rocketBatches.push_back(std::move(batch));batch=std::move(next);}
                }
                if(!batch.xyz.empty())rocketBatches.push_back(std::move(batch));
            }
        }
        if(rocketBatches.empty()){log(("ROCKET no renderable triangles "+file).c_str());return false;}
        log(("ROCKET model loaded "+file+" triangles="+std::to_string(total)).c_str());return true;
    }catch(...){clearRocketModel();log("ROCKET model load failed");return false;}
}
void drawRocketModel(){
    if(!rocketModelReady())return;
    // Camera-space chase model, independent of the add-on's historical orbit.
    // Render on the graphics owner, with bounded client batches as for Voyager.
    const GLenum caps[]={GL_LIGHTING,GL_BLEND,GL_DEPTH_TEST,GL_CULL_FACE,GL_TEXTURE_2D};
    GLboolean old[5];for(unsigned i=0;i<5;++i)old[i]=glIsEnabled(caps[i]);
    glDisable(GL_LIGHTING);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();
    const GLfloat projection[16]={1.133337f,0,0,0,0,2,0,0,0,0,-1.013423f,-1,0,0,-.4026846f,0};glLoadMatrixf(projection);
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    glTranslatef(0,-.7f,-4.3f);glRotatef(20,1,0,0);glRotatef(180,0,1,0);
    glActiveTexture(GL_TEXTURE0);glClientActiveTexture(GL_TEXTURE0);
    bindModelBuffer(GL_ARRAY_BUFFER_ARB,0);bindModelBuffer(GL_ELEMENT_ARRAY_BUFFER_ARB,0);
    glDisableClientState(GL_COLOR_ARRAY);glDisableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_VERTEX_ARRAY);
    for(const auto& b:rocketBatches){
        Texture* tex=b.tex>=0?GetTextureManager()->find(b.tex):nullptr;
        if(tex){glEnable(GL_TEXTURE_2D);tex->bind();glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);glEnableClientState(GL_TEXTURE_COORD_ARRAY);glTexCoordPointer(2,GL_FLOAT,0,b.uv.data());glColor4f(1,1,1,1);}
        else{glDisable(GL_TEXTURE_2D);glDisableClientState(GL_TEXTURE_COORD_ARRAY);glColor4f(b.r,b.g,b.b,1);}
        glVertexPointer(3,GL_FLOAT,0,b.xyz.data());glDrawArrays(GL_TRIANGLES,0,b.xyz.size()/3);
    }
    glDisableClientState(GL_VERTEX_ARRAY);glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glMatrixMode(GL_MODELVIEW);
    for(unsigned i=0;i<5;++i){if(old[i])glEnable(caps[i]);else glDisable(caps[i]);}
    glColor4f(1,1,1,1);glCheckpoint("rocket_model");
}


}
