// SPDX-License-Identifier: GPL-2.0-or-later
// Desktop GLU utilities used by the original renderer, implemented locally.
#include <GL/gl.h>
#include <GL/glu.h>
#include <cmath>
extern "C" void gluOrtho2D(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top) {
    glOrtho(left,right,bottom,top,-1.0,1.0);
}
static void multiply(const GLdouble* m,const GLdouble* v,GLdouble* result){
    for(int row=0;row<4;++row){
        result[row]=0;
        for(int col=0;col<4;++col)result[row]+=m[col*4+row]*v[col];
    }
}
extern "C" GLint gluProject(GLdouble x,GLdouble y,GLdouble z,
                            const GLdouble model[16],const GLdouble projection[16],
                            const GLint viewport[4],GLdouble* wx,GLdouble* wy,GLdouble* wz){
    if(!wx||!wy||!wz)return GL_FALSE;
    const GLdouble object[4]={x,y,z,1.0};
    GLdouble eye[4],clip[4];
    multiply(model,object,eye);multiply(projection,eye,clip);
    if(clip[3]==0.0||!std::isfinite(clip[3]))return GL_FALSE;
    *wx=viewport[0]+(clip[0]/clip[3]+1.0)*0.5*viewport[2];
    *wy=viewport[1]+(clip[1]/clip[3]+1.0)*0.5*viewport[3];
    *wz=(clip[2]/clip[3]+1.0)*0.5;
    return GL_TRUE;
}
