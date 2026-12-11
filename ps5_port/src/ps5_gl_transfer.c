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

static PFNGLTEXIMAGE2DPROC native_image;
static PFNGLTEXSUBIMAGE2DPROC native_subimage;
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

void ps5_gl_install_transfers(void)
{
    if (native_image || !glad_glTexImage2D || !glad_glTexSubImage2D) return;
    native_image=glad_glTexImage2D;
    native_subimage=glad_glTexSubImage2D;
    glad_glTexImage2D=image_2d;
    glad_glTexSubImage2D=subimage_2d;
    ps5_boot_stage("a","[TEXTURA] Envios 2D por memoria limitados a 8192 bytes");
}
