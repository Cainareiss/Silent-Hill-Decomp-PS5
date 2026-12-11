/* Real desktop GL contract; the production function is extracted by the runner. */
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <PsyX/PsyX_render.h>
GLuint g_glVertexArray[2], g_glVertexBuffer[2];
int g_curVertexBuffer;
#include "vertex_binding.inc"
int main() {
    setenv("EGL_PLATFORM","surfaceless",1);
    EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    assert(eglInitialize(d,nullptr,nullptr)); assert(eglBindAPI(EGL_OPENGL_API));
    EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_NONE};
    EGLConfig cfg; EGLint count;
    assert(eglChooseConfig(d,attrs,&cfg,1,&count)&&count==1);
    EGLint ca[]={EGL_CONTEXT_MAJOR_VERSION_KHR,3,EGL_CONTEXT_MINOR_VERSION_KHR,3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,EGL_NONE};
    EGLContext ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ca); assert(ctx!=EGL_NO_CONTEXT);
    assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
    assert(gladLoadGLLoader((GLADloadproc)eglGetProcAddress));
    glGenVertexArrays(2,g_glVertexArray);glGenBuffers(2,g_glVertexBuffer);
    GLuint unrelated;glGenBuffers(1,&unrelated);glBindBuffer(GL_ARRAY_BUFFER,unrelated);
    const char marker[]="Overlay data must survive the PSX upload";
    glBufferData(GL_ARRAY_BUFFER,sizeof(marker),marker,GL_STATIC_DRAW);
    for(int frame=0;frame<12;++frame) {
        // A previously rendered overlay, or no VBO at all, precedes this batch.
        glBindBuffer(GL_ARRAY_BUFFER,frame%2?unrelated:0);
        const int slot=g_curVertexBuffer;
        GR_BindVertexBuffer();
        GLint bound;glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&bound);
        if(bound!=(GLint)g_glVertexBuffer[slot]) {
            fprintf(stderr,"FAIL: frame %d captured buffer %d, expected %u\n",frame,bound,g_glVertexBuffer[slot]);
            return 2;
        }
        const unsigned attribs[]={a_position,a_zw,a_texcoord,a_color,a_extra,a_pgxp,a_normal,a_viewpos,a_geom3d,a_uvlim};
        for(unsigned a:attribs) {
            glGetVertexAttribiv(a,GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING,&bound);
            assert(bound==(GLint)g_glVertexBuffer[slot]);
        }
        GrVertex verts[3]={}; verts[0].x=(short)frame;verts[1].u=173;verts[2].clut=139;
        glBufferData(GL_ARRAY_BUFFER,sizeof(verts),nullptr,GL_STREAM_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(verts),verts);
        GrVertex got[3];glGetBufferSubData(GL_ARRAY_BUFFER,0,sizeof(got),got);
        assert(!memcmp(got,verts,sizeof(got)));
        glBindBuffer(GL_ARRAY_BUFFER,unrelated);
        char old[sizeof(marker)];glGetBufferSubData(GL_ARRAY_BUFFER,0,sizeof(old),old);
        assert(!memcmp(old,marker,sizeof(old)));assert(glGetError()==GL_NO_ERROR);
    }
    puts("VBO: 12 alternating batches; all attributes correct; overlay storage preserved (real Mesa GL)");
    glDeleteBuffers(1,&unrelated);glDeleteBuffers(2,g_glVertexBuffer);glDeleteVertexArrays(2,g_glVertexArray);
    eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(d,ctx);eglTerminate(d);
}
