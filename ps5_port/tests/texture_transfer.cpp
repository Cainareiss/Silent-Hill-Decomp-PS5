// Exercise production PS5 upload wrappers with a byte-accurate GL substitute.
#include <cassert>
#include <cstring>
#include <vector>
#include "../src/ps5_gl_transfer.c"
static GLint alignValue=4, rowValue, skipRows, skipPixels, pbo;
static int targetW, targetH, calls, allocations;
static size_t bpp;
static bool bounded=true;
static const void* lastPointer;
static std::vector<unsigned char> pixels;
extern "C" {
void ps5_boot_stage(const char*,const char*) {}
void ps5_trace_checkpoint(const char*,int,int) {}
void ps5_trace_mark(const char*,int,int) {}
void ps5_trace_gpu(const char*,int,int,int,int) {}
}
static GLint* state(GLenum name) {
    switch(name) {
    case GL_UNPACK_ALIGNMENT:return &alignValue;
    case GL_UNPACK_ROW_LENGTH:return &rowValue;
    case GL_UNPACK_SKIP_ROWS:return &skipRows;
    case GL_UNPACK_SKIP_PIXELS:return &skipPixels;
    case GL_PIXEL_UNPACK_BUFFER_BINDING:return &pbo;
    default:assert(false);return nullptr;
    }
}
static void copy(GLenum,GLint,GLint x,GLint y,GLsizei w,GLsizei h,
                 GLenum format,GLenum type,const void* source) {
    ++calls; lastPointer=source;
    if(!bounded) return;
    assert(!pbo && alignValue==1 && !rowValue && !skipRows && !skipPixels);
    assert(pixel_bytes(format,type)==bpp && size_t(w)*h*bpp<=8192);
    assert(x>=0 && y>=0 && x+w<=targetW && y+h<=targetH);
    for(int i=0;i<h;++i)
        std::memcpy(pixels.data()+((y+i)*targetW+x)*bpp,
                    static_cast<const unsigned char*>(source)+i*w*bpp,w*bpp);
}
static void alloc(GLenum,GLint,GLint,GLsizei w,GLsizei h,GLint,
                  GLenum format,GLenum type,const void* source) {
    ++allocations; lastPointer=source;
    if(!bounded) return;
    assert(!source);targetW=w;targetH=h;bpp=pixel_bytes(format,type);
    pixels.assign(size_t(w)*h*bpp,0);
}
static void run(int w,int h,GLenum format,GLenum type,int alignment,
                int extra,int rows,int columns,bool sub) {
    bpp=pixel_bytes(format,type);
    alignValue=alignment;rowValue=extra?w+extra:0;skipRows=rows;skipPixels=columns;
    size_t pitch=((w+extra)*bpp+alignment-1)&~size_t(alignment-1);
    std::vector<unsigned char> data((h+rows)*pitch+columns*bpp+16);
    for(size_t n=0;n<data.size();++n)data[n]=(n*37+n/11)%251;
    calls=allocations=0;
    int x=sub?3:0,y=sub?2:0;
    if(sub){targetW=w+8;targetH=h+7;pixels.assign(size_t(targetW)*targetH*bpp,0);}
    if(sub)glTexSubImage2D(GL_TEXTURE_2D,2,x,y,w,h,format,type,data.data());
    else glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,format,type,data.data());
    assert(calls>1 && allocations==(sub?0:1));
    for(int r=0;r<targetH;++r)for(int c=0;c<targetW;++c)for(size_t b=0;b<bpp;++b){
        unsigned char expected=0;
        if(r>=y && r<y+h && c>=x && c<x+w)
            expected=data[(r-y+rows)*pitch+(c-x+columns)*bpp+b];
        assert(pixels[(r*targetW+c)*bpp+b]==expected);
    }
    assert(alignValue==alignment && rowValue==(extra?w+extra:0));
    assert(skipRows==rows && skipPixels==columns && pbo==0);
}
int main() {
    glad_glGetIntegerv=+[](GLenum n,GLint*v){*v=*state(n);};
    glad_glPixelStorei=+[](GLenum n,GLint v){*state(n)=v;};
    glad_glTexImage2D=alloc;glad_glTexSubImage2D=copy;
    ps5_gl_install_transfers();ps5_gl_install_transfers(); // idempotent
    for(bool sub:{false,true}) {
        run(256,96,GL_RGBA,GL_UNSIGNED_BYTE,4,0,0,0,sub); // font atlas
        run(8192,7,GL_RGBA,GL_UNSIGNED_BYTE,8,0,0,0,sub); // wide TTF
        run(317,41,GL_RGB,GL_UNSIGNED_BYTE,8,13,2,4,sub); // padded RGB
        run(1024,512,GL_RG,GL_UNSIGNED_BYTE,4,0,0,0,sub); // PSX VRAM
        run(321,31,GL_RGBA,GL_UNSIGNED_SHORT_5_5_5_1,8,7,3,2,sub);
        run(500,17,GL_RGBA,GL_FLOAT,8,0,0,0,sub);
    }
    bounded=false;
    unsigned char small[64]{}; calls=allocations=0;
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,4,4,0,GL_RGBA,GL_UNSIGNED_BYTE,small);
    assert(allocations==1 && calls==0 && lastPointer==small);
    pbo=9;
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1024,512,GL_RG,GL_UNSIGNED_BYTE,(void*)128);
    assert(calls==1 && lastPointer==(void*)128 && pbo==9);
    pbo=0;
    glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X,0,GL_RGBA8,256,256,0,GL_RGBA,GL_UNSIGNED_BYTE,small);
    assert(allocations==2 && lastPointer==small);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,256,256,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    assert(allocations==3 && !lastPointer);
    puts("texture transfers: 12 byte-exact cases, state restoration and passthrough passed");
}
