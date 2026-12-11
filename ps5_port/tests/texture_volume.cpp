#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include "../src/ps5_gl_transfer.c"
extern "C" {
void ps5_boot_stage(const char*,const char*) {}
void ps5_trace_checkpoint(const char*,int,int) {}
void ps5_trace_mark(const char*,int,int) {}
void ps5_trace_gpu(const char*,int,int,int,int) {}
}
static PFNGLTEXSUBIMAGE3DPROC real3d;
static size_t max_bytes,calls;
static void APIENTRY inspect3d(GLenum t,GLint l,GLint x,GLint y,GLint z,GLsizei w,GLsizei h,GLsizei d,GLenum f,GLenum type,const void *data) {
    GLint pbo;glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&pbo);
    size_t bytes=size_t(w)*h*d*pixel_bytes(f,type);
    if(!pbo){assert(bytes<=8192);if(bytes>max_bytes)max_bytes=bytes;}
    ++calls;real3d(t,l,x,y,z,w,h,d,f,type,data);
}
static void volume(int w,int h,int d,int pad,int skip,int image_pad,bool allocation) {
    int tw=w+2,th=h+3,td=d+2,alignment=8;
    int row=w+pad,image_h=h+image_pad;
    size_t pitch=(size_t(row)*2+alignment-1)&~size_t(alignment-1),plane=pitch*image_h;
    size_t offset=plane+pitch*skip+2;
    std::vector<unsigned char> source(offset+plane*d+64),expected(size_t(w)*h*d*2);
    for(size_t i=0;i<source.size();++i)source[i]=(i*37+i/13)%251;
    for(int z=0;z<d;++z)for(int y=0;y<h;++y)
        memcpy(expected.data()+(size_t(z)*h+y)*w*2,source.data()+offset+z*plane+y*pitch,w*2);
    GLuint tex;glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D_ARRAY,tex);
    const GLenum keys[]={GL_UNPACK_ALIGNMENT,GL_UNPACK_ROW_LENGTH,GL_UNPACK_SKIP_ROWS,GL_UNPACK_SKIP_PIXELS,GL_UNPACK_IMAGE_HEIGHT,GL_UNPACK_SKIP_IMAGES};
    int values[]={alignment,row,skip,1,image_h,1};
    if(!allocation)glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_RG8,tw,th,td,0,GL_RG,GL_UNSIGNED_BYTE,nullptr);
    for(int i=0;i<6;++i)glPixelStorei(keys[i],values[i]);
    if(allocation) {tw=w;th=h;td=d;glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_RG8,w,h,d,0,GL_RG,GL_UNSIGNED_BYTE,source.data());}
    else glTexSubImage3D(GL_TEXTURE_2D_ARRAY,0,1,2,1,w,h,d,GL_RG,GL_UNSIGNED_BYTE,source.data());
    for(int i=0;i<6;++i){GLint got;glGetIntegerv(keys[i],&got);assert(got==values[i]);glPixelStorei(keys[i],i==0?4:0);}
    glPixelStorei(GL_PACK_ALIGNMENT,1);
    std::vector<unsigned char> dest(size_t(tw)*th*td*2);
    glGetTexImage(GL_TEXTURE_2D_ARRAY,0,GL_RG,GL_UNSIGNED_BYTE,dest.data());
    for(int z=0;z<d;++z)for(int y=0;y<h;++y){
        size_t off=((size_t(z+(allocation?0:1))*th+y+(allocation?0:2))*tw+(allocation?0:1))*2;
        assert(!memcmp(dest.data()+off,expected.data()+(size_t(z)*h+y)*w*2,w*2));
    }
    assert(glGetError()==GL_NO_ERROR);glDeleteTextures(1,&tex);
}
static void packed() {
    GLuint tex[3],pbo;glGenTextures(3,tex);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,tex[0]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RG8,1024,512,0,GL_RG,GL_UNSIGNED_BYTE,nullptr);
    glBindTexture(GL_TEXTURE_2D,tex[1]);glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,tex[2]);
    glGenBuffers(1,&pbo);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,pbo);glBufferData(GL_PIXEL_UNPACK_BUFFER,64,nullptr,GL_STATIC_DRAW);
    glPixelStorei(GL_UNPACK_ALIGNMENT,8);glPixelStorei(GL_UNPACK_ROW_LENGTH,1200);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,7);glPixelStorei(GL_UNPACK_SKIP_PIXELS,3);
    std::vector<unsigned char> src(1024*512*2),got(src.size());for(size_t i=0;i<src.size();++i)src[i]=(i*13+i/57)%253;
    ps5_gl_upload_packed_rg(tex[0],0,0,1024,512,src.data());
    GLint value;glGetIntegerv(GL_ACTIVE_TEXTURE,&value);assert(value==GL_TEXTURE2);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&value);assert(value==(GLint)tex[2]);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&value);assert(value==(GLint)pbo);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH,&value);assert(value==1200);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS,&value);assert(value==7);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&value);assert(value==3);
    glGetIntegerv(GL_UNPACK_ALIGNMENT,&value);assert(value==8);
    glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D,&value);assert(value==(GLint)tex[1]);
    glBindTexture(GL_TEXTURE_2D,tex[0]);glGetTexImage(GL_TEXTURE_2D,0,GL_RG,GL_UNSIGNED_BYTE,got.data());
    assert(got==src);assert(glGetError()==GL_NO_ERROR);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);glDeleteBuffers(1,&pbo);glDeleteTextures(3,tex);
}
int main() {
    setenv("EGL_PLATFORM","surfaceless",1);
    EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);assert(eglInitialize(d,nullptr,nullptr));assert(eglBindAPI(EGL_OPENGL_API));
    EGLint attrs[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_NONE};
    EGLConfig cfg;EGLint count;assert(eglChooseConfig(d,attrs,&cfg,1,&count)&&count==1);
    EGLint ca[]={EGL_CONTEXT_MAJOR_VERSION_KHR,3,EGL_CONTEXT_MINOR_VERSION_KHR,3,EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,EGL_NONE};
    EGLContext ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ca);assert(ctx!=EGL_NO_CONTEXT);
    assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));assert(gladLoadGLLoader((GLADloadproc)eglGetProcAddress));
    real3d=glad_glTexSubImage3D;glad_glTexSubImage3D=inspect3d;ps5_gl_install_transfers();
    volume(256,256,3,0,0,0,true);volume(257,73,2,5,2,8,false);
    volume(4097,3,2,3,1,4,false);packed();
    printf("Texture arrays: byte-exact RG8, offsets/pitches/layers, maximum transfer=%zu bytes (%zu calls); packed VRAM state isolation passed (real Mesa GL)\n",max_bytes,calls);
    eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(d,ctx);eglTerminate(d);
}
