/* SPDX-License-Identifier: GPL-3.0-or-later
 * Bounded client-memory uploads for the PS5 GL driver. Installed once after
 * GLAD, on the rendering thread. Covers fonts, menu art and texture overrides.
 * Pixel-buffer uploads retain their original GL semantics and bypass this path.
 */
#include <PsyX/common/glad.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include "ps5_boot_trace.h"
#include "ps5_trace.h"
#include "ps5_gpu_diag.h"

/* CPU PSX VRAM is always tightly packed RG8. Do not inherit a PBO, texture
 * unit, row pitch or skip left by an overlay, font upload or video player. */
void ps5_gl_upload_packed_rg(unsigned texture,int x,int y,int w,int h,const void *pixels)
{
    GLint active=GL_TEXTURE0,bound=0,pbo=0,align=4,row=0,skip_r=0,skip_p=0;
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&pbo);
    glGetIntegerv(GL_UNPACK_ALIGNMENT,&align);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS,&skip_r);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&skip_p);
    glBindTexture(GL_TEXTURE_2D,texture);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    ps5_trace_gpu("VRAM RG8 upload",0,w,h,0);
    const unsigned char *src=(const unsigned char*)pixels;
    const int rows=w>0?8192/(w*2):0;
    if(rows>0) {
        for(int sy=0;sy<h;sy+=rows) {
            int count=h-sy<rows?h-sy:rows;
            glTexSubImage2D(GL_TEXTURE_2D,0,x,y+sy,w,count,GL_RG,GL_UNSIGNED_BYTE,src+(size_t)sy*w*2);
        }
    }
    ps5_trace_gpu("VRAM RG8 upload",1,w,h,0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,align);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,row);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,skip_r);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,skip_p);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,pbo);
    glBindTexture(GL_TEXTURE_2D,bound);
    glActiveTexture(active);
}

static PFNGLTEXIMAGE2DPROC native_image;
static PFNGLTEXSUBIMAGE2DPROC native_subimage;
static PFNGLTEXIMAGE3DPROC native_image3d;
static PFNGLTEXSUBIMAGE3DPROC native_subimage3d;
static unsigned logged;

static size_t pixel_bytes(GLenum format, GLenum type)
{
    size_t channels;
    switch (format) {
    case GL_RED: case GL_ALPHA: case GL_LUMINANCE: case GL_DEPTH_COMPONENT: channels=1; break;
    case GL_RG: case GL_LUMINANCE_ALPHA: channels=2; break;
    case GL_RGB: case GL_BGR: channels=3; break;
    case GL_RGBA: case GL_BGRA: channels=4; break;
    default: return 0;
    }
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return channels;
    case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: return channels*2;
    case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return channels*4;
    case GL_UNSIGNED_SHORT_5_6_5: case GL_UNSIGNED_SHORT_5_6_5_REV:
    case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_4_4_4_4_REV:
    case GL_UNSIGNED_SHORT_5_5_5_1: case GL_UNSIGNED_SHORT_1_5_5_5_REV: return 2;
    case GL_UNSIGNED_INT_8_8_8_8: case GL_UNSIGNED_INT_8_8_8_8_REV:
    case GL_UNSIGNED_INT_10_10_10_2: case GL_UNSIGNED_INT_2_10_10_10_REV: return 4;
    default: return 0;
    }
}

static int client_upload(GLenum target, GLsizei w, GLsizei h, GLenum format,
                         GLenum type, const void* data, size_t* bytes)
{
    GLint pbo=0;
    *bytes=pixel_bytes(format,type);
    if (target!=GL_TEXTURE_2D || !data || !*bytes || w<=0 || h<=0 || w>65536 || h>65536)
        return 0;
    if ((size_t)w*(size_t)h*(*bytes)<=8192) return 0;
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&pbo);
    return pbo==0;
}

static void upload(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h,
                   GLenum format, GLenum type, const void* data, size_t bytes)
{
    GLint alignment=4,row_length=0,skip_rows=0,skip_pixels=0;
    glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row_length);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS,&skip_rows);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&skip_pixels);
    const size_t row_bytes=(size_t)w*bytes;
    const size_t source_bytes=(size_t)(row_length>0?row_length:w)*bytes;
    const size_t pitch=(source_bytes+(size_t)alignment-1)&~((size_t)alignment-1);
    const unsigned char* src=(const unsigned char*)data+(size_t)skip_rows*pitch+(size_t)skip_pixels*bytes;
    const int report=row_bytes*(size_t)h>8192 && logged++<48;
    if (report) {
        char line[192];
        snprintf(line,sizeof(line),"[TEXTURA] upload level=%d rect=%d,%d %dx%d format=0x%x type=0x%x limit=8192",
                 level,x,y,w,h,format,type);
        ps5_boot_stage("a",line);
        ps5_trace_checkpoint("textura: iniciar envio (largura, altura)",w,h);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    if (row_bytes<=8192 && pitch==row_bytes) {
        const int per=(int)(8192/row_bytes);
        for (int row=0;row<h;row+=per) {
            int rows=h-row<per?h-row:per;
            ps5_trace_mark("textura: faixa (linha, linhas)",y+row,rows);
            native_subimage(target,level,x,y+row,w,rows,format,type,src+(size_t)row*pitch);
        }
    } else {
        const int per=(int)(8192/bytes);
        for (int row=0;row<h;++row) {
            for (int column=0;column<w;column+=per) {
                int width=w-column<per?w-column:per;
                ps5_trace_mark("textura: trecho (x, y)",x+column,y+row);
                native_subimage(target,level,x+column,y+row,width,1,format,type,
                                src+(size_t)row*pitch+(size_t)column*bytes);
            }
        }
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,row_length);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,skip_rows);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,skip_pixels);
    if (report) ps5_trace_checkpoint("textura: envio retornou (largura, altura)",w,h);
}

static void APIENTRY image_2d(GLenum target, GLint level, GLint internal, GLsizei w,
                             GLsizei h, GLint border, GLenum format, GLenum type, const void* data)
{
    size_t bytes=0;
    if (border!=0 || !client_upload(target,w,h,format,type,data,&bytes)) {
        native_image(target,level,internal,w,h,border,format,type,data);
        return;
    }
    native_image(target,level,internal,w,h,border,format,type,NULL);
    upload(target,level,0,0,w,h,format,type,data,bytes);
}

static void APIENTRY subimage_2d(GLenum target, GLint level, GLint x, GLint y, GLsizei w,
                                GLsizei h, GLenum format, GLenum type, const void* data)
{
    size_t bytes=0;
    if (x<0 || y<0 || (w>0 && x>INT_MAX-w) || (h>0 && y>INT_MAX-h) ||
        !client_upload(target,w,h,format,type,data,&bytes)) {
        native_subimage(target,level,x,y,w,h,format,type,data);
        return;
    }
    upload(target,level,x,y,w,h,format,type,data,bytes);
}

static int client_volume(GLenum target,GLsizei w,GLsizei h,GLsizei d,GLenum format,
                         GLenum type,const void *data,size_t *bytes)
{
    GLint pbo=0;
    *bytes=pixel_bytes(format,type);
    if((target!=GL_TEXTURE_2D_ARRAY && target!=GL_TEXTURE_3D) || !data || !*bytes ||
       w<=0 || h<=0 || d<=0 || w>65536 || h>65536 || d>65536) return 0;
    if((size_t)w*h*d*(*bytes)<=8192) return 0;
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&pbo);
    return pbo==0;
}
static void upload_volume(GLenum target,GLint level,GLint x,GLint y,GLint z,
                           GLsizei w,GLsizei h,GLsizei d,GLenum format,GLenum type,
                           const void *data,size_t bytes)
{
    const GLenum keys[]={GL_UNPACK_ALIGNMENT,GL_UNPACK_ROW_LENGTH,GL_UNPACK_SKIP_ROWS,
        GL_UNPACK_SKIP_PIXELS,GL_UNPACK_IMAGE_HEIGHT,GL_UNPACK_SKIP_IMAGES};
    GLint state[6]={4,0,0,0,0,0};
    for(int i=0;i<6;++i) glGetIntegerv(keys[i],&state[i]);
    size_t source_row=(size_t)(state[1]>0?state[1]:w)*bytes;
    size_t pitch=(source_row+(size_t)state[0]-1)&~((size_t)state[0]-1);
    size_t image_pitch=(size_t)(state[4]>0?state[4]:h)*pitch;
    const unsigned char *src=(const unsigned char*)data+(size_t)state[5]*image_pitch+
        (size_t)state[2]*pitch+(size_t)state[3]*bytes;
    for(int i=0;i<6;++i) glPixelStorei(keys[i],i==0?1:0);
    static unsigned volume_logs;
    if(volume_logs++<32) {
        char line[180];snprintf(line,sizeof(line),"[TEXTURA-ARRAY] %dx%dx%d dst=%d,%d,%d formato=0x%x tipo=0x%x max_envio=8192",w,h,d,x,y,z,format,type);
        ps5_boot_stage("a",line);
    }
    ps5_trace_gpu("glTexSubImage3D faixas",0,w,h,0);
    size_t row_bytes=(size_t)w*bytes;
    for(int layer=0;layer<d;++layer) {
        if(row_bytes<=8192 && pitch==row_bytes) {
            int step=(int)(8192/row_bytes);
            for(int row=0;row<h;row+=step) {
                int count=h-row<step?h-row:step;
                native_subimage3d(target,level,x,y+row,z+layer,w,count,1,format,type,
                    src+(size_t)layer*image_pitch+(size_t)row*pitch);
            }
        } else for(int row=0;row<h;++row) {
            int step=(int)(8192/bytes);
            for(int column=0;column<w;column+=step) {
                int count=w-column<step?w-column:step;
                native_subimage3d(target,level,x+column,y+row,z+layer,count,1,1,format,type,
                    src+(size_t)layer*image_pitch+(size_t)row*pitch+(size_t)column*bytes);
            }
        }
    }
    ps5_trace_gpu("glTexSubImage3D faixas",1,w,h,0);
    for(int i=0;i<6;++i) glPixelStorei(keys[i],state[i]);
}
static void APIENTRY image_3d(GLenum target,GLint level,GLint internal,GLsizei w,GLsizei h,
                              GLsizei d,GLint border,GLenum format,GLenum type,const void *data)
{
    size_t bytes;
    ps5_trace_gpu("glTexImage3D",0,w,d,0);
    if(border || !client_volume(target,w,h,d,format,type,data,&bytes))
        native_image3d(target,level,internal,w,h,d,border,format,type,data);
    else {
        native_image3d(target,level,internal,w,h,d,border,format,type,NULL);
        upload_volume(target,level,0,0,0,w,h,d,format,type,data,bytes);
    }
    ps5_trace_gpu("glTexImage3D",1,w,d,0);
}
static void APIENTRY subimage_3d(GLenum target,GLint level,GLint x,GLint y,GLint z,
                                 GLsizei w,GLsizei h,GLsizei d,GLenum format,GLenum type,const void *data)
{
    size_t bytes;
    if(x<0 || y<0 || z<0 || (w>0 && x>INT_MAX-w) || (h>0 && y>INT_MAX-h) ||
       (d>0 && z>INT_MAX-d) || !client_volume(target,w,h,d,format,type,data,&bytes)) {
        native_subimage3d(target,level,x,y,z,w,h,d,format,type,data);return;
    }
    upload_volume(target,level,x,y,z,w,h,d,format,type,data,bytes);
}

void ps5_gl_install_transfers(void)
{
    if (native_image || !glad_glTexImage2D || !glad_glTexSubImage2D) return;
    native_image=glad_glTexImage2D;
    native_subimage=glad_glTexSubImage2D;
    glad_glTexImage2D=image_2d;
    glad_glTexSubImage2D=subimage_2d;
    if(glad_glTexImage3D && glad_glTexSubImage3D) {
        native_image3d=glad_glTexImage3D; native_subimage3d=glad_glTexSubImage3D;
        glad_glTexImage3D=image_3d; glad_glTexSubImage3D=subimage_3d;
    }
    ps5_boot_stage("a","[TEXTURA] Envios 2D/3D/ARRAY por memoria limitados a 8192 bytes; PBO preservado");
}
