// SPDX-License-Identifier: GPL-3.0-or-later
// Actual FMV and MDEC code with mocked console display/input/audio APIs.
#include <cassert>
#include <cstdint>
#include <string>
#include <type_traits>
#include "../../pc_port/src/fmv/fmv_player.cpp"
#undef printf
static int frames, audio, shader_failure;
static int upload_calls, allocations, draw_calls, next_row, tex_w, tex_h;
static int fail_upload_at;
static bool fail_allocation;
static GLenum gl_error;
static GLint unpack_buffer=91, unpack_alignment=8, unpack_row_length=731;
static GLint unpack_skip_rows=3, unpack_skip_pixels=9;
static std::vector<unsigned char> expected_pixels;
static std::string transcript;
static const char *disc = "fixture.bin";
extern "C" {
FILE *g_ShDebugLog = nullptr;
const char* PcPort_GetGameDataPath(void) { return "."; }
const char* PcPort_GetGameDiscPath(void) { return disc; }
unsigned int PcPort_FileTableStartSector(int) { return 0; }
void ps5_boot_stage(const char*, const char *s) { transcript += s; transcript += '\n'; }
void ps5_trace_checkpoint(const char *s, int, int) { ps5_boot_stage("",s); }
void ps5_trace_mark(const char*, int, int) {}
void ps5_audio_report(const char*) {}
int PsyX_Pad_SkipButtonHeld(void) { return 0; }
int PsyX_AudioPushXaFrames(const int16_t*,uint32_t f,uint32_t,uint32_t) { audio+=(int)f; return 0; }
void PsyX_AudioResetXa(void) {}
void PsyX_AudioSetXaMasterGain(double) {}
void SpuSetCommonCDVolume(short,short) {}
void SsSetSerialAttr(char,char,char) {}
void Util_InitHPCTimer(timerCtx_t*) {}
double Util_GetHPCTime(timerCtx_t*,int) { return 1.0/15; }
void SDL_PumpEvents(void) {}
void SDL_FlushEvent(Uint32) {}
int SDL_PollEvent(SDL_Event*) { return 0; }
const Uint8* SDL_GetKeyboardState(int*) { static Uint8 keys[512]; return keys; }
void SDL_Delay(Uint32) {}
const char* PsyX_Shader_Preamble(int,int) { return "#version 330 core\n"; }
GLuint GR_ScreenFBO(void) { return 1; }
}
int g_windowWidth=1920, g_windowHeight=1080;
void PsyX_Exit() { abort(); }
void GR_PostProcess() {}
static void check_restored() {
    assert(unpack_buffer==91 && unpack_alignment==8 && unpack_row_length==731);
    assert(unpack_skip_rows==3 && unpack_skip_pixels==9);
}
void GR_SwapWindow() { check_restored(); frames++; }
void GR_InvalidateViewScissorCache() {}

template<typename R,typename... A> R nop(A...) { if constexpr (!std::is_void<R>::value) return R{}; }
template<typename R,typename... A> auto mock(R(*)(A...)) -> R(*)(A...) { return nop<R,A...>; }
#include "gl-mocks.inc"
static GLint* unpack_value(GLenum e) {
    switch(e) {
    case GL_PIXEL_UNPACK_BUFFER_BINDING: return &unpack_buffer;
    case GL_UNPACK_ALIGNMENT: return &unpack_alignment;
    case GL_UNPACK_ROW_LENGTH: return &unpack_row_length;
    case GL_UNPACK_SKIP_ROWS: return &unpack_skip_rows;
    case GL_UNPACK_SKIP_PIXELS: return &unpack_skip_pixels;
    default: return nullptr;
    }
}
static void check_unpack() {
    assert(unpack_buffer==0 && unpack_alignment==1 && unpack_row_length==0);
    assert(unpack_skip_rows==0 && unpack_skip_pixels==0);
}
static void init_mocks() {
    assign_gl_mocks();
    glad_glCreateShader=+[](GLenum)->GLuint{return 1;};
    glad_glCreateProgram=+[]()->GLuint{return 2;};
    glad_glGetShaderiv=+[](GLuint,GLenum,GLint *v){*v=!shader_failure;};
    glad_glGetProgramiv=+[](GLuint,GLenum,GLint *v){*v=1;};
    glad_glGenTextures=+[](GLsizei n,GLuint *v){while(n--)*v++=3;};
    glad_glGenVertexArrays=+[](GLsizei n,GLuint *v){while(n--)*v++=4;};
    glad_glGenBuffers=+[](GLsizei n,GLuint *v){while(n--)*v++=5;};
    glad_glGetIntegerv=+[](GLenum e,GLint *v){
        if(auto p=unpack_value(e)) *v=*p;
        else *v=e==GL_MAX_TEXTURE_SIZE?4096:0;
    };
    glad_glPixelStorei=+[](GLenum e,GLint v){auto p=unpack_value(e);assert(p);*p=v;};
    glad_glBindBuffer=+[](GLenum e,GLuint v){if(e==GL_PIXEL_UNPACK_BUFFER)unpack_buffer=v;};
    glad_glGetError=+[]()->GLenum {auto error=gl_error;gl_error=GL_NO_ERROR;return error;};
    glad_glGetFloatv=+[](GLenum,GLfloat *v){for(int i=0;i<4;i++)v[i]=0;};
    glad_glTexImage2D=+[](GLenum,GLint,GLint internal,GLsizei w,GLsizei h,GLint,GLenum f,GLenum type,const void *v){
        check_unpack();
        assert(internal==GL_RGBA8 && f==GL_RGBA && type==GL_UNSIGNED_BYTE && !v);
        allocations++;
        if(fail_allocation){gl_error=GL_OUT_OF_MEMORY;return;}
        tex_w=w;tex_h=h;
    };
    glad_glTexSubImage2D=+[](GLenum,GLint,GLint x,GLint y,GLsizei w,GLsizei h,GLenum f,GLenum type,const void *v){
        check_unpack();
        assert(x==0 && y==next_row && w==tex_w && y+h<=tex_h);
        assert(w>0 && h>0 && w*h*4<=8192 && f==GL_RGBA && type==GL_UNSIGNED_BYTE);
        upload_calls++;
        if(upload_calls==fail_upload_at){gl_error=GL_OUT_OF_MEMORY;return;}
        const auto pixels=(const unsigned char*)v;
        for(int i=0;i<w*h*4;i++) {
            unsigned char expected=expected_pixels.empty() ? (i%4==3?255:128) : expected_pixels[y*w*4+i];
            assert(pixels[i]==expected);
        }
        next_row+=h;
    };
    glad_glDrawArrays=+[](GLenum,GLint,GLsizei){
        check_restored();
        assert(next_row==tex_h);next_row=0;draw_calls++;
    };
}
static void check_pattern(int w,int h,bool rgba) {
    const int channels=rgba?4:3;
    std::vector<unsigned char> source(w*h*channels);
    expected_pixels.resize(w*h*4);
    for(int i=0;i<w*h;i++) {
        for(int c=0;c<channels;c++) {
            auto value=(unsigned char)((i*7+(i/w)*19+c*53)%256);
            source[i*channels+c]=expected_pixels[i*4+c]=value;
        }
        if(!rgba)expected_pixels[i*4+3]=255;
    }
    next_row=upload_calls=0;
    assert(DrawVideoFrameEx(source.data(),w,h,rgba));
    int rows=8192/(w*4);
    assert(upload_calls==(h+rows-1)/rows);
    check_restored();
    expected_pixels.clear();
}
int main() {
    init_mocks();
    assert(FMV_Play(1,0)==-1);
    disc="missing.bin";
    assert(FMV_Play(2053,0)==-1);
    disc="fixture.bin";
    shader_failure=1;
    assert(FMV_Play(2053,0)==-1 && frames==0);
    assert(transcript.find("Video resources unavailable")!=std::string::npos);
    FMV_Shutdown();
    shader_failure=0;
    for(int i=0;i<30;i++) {
        frames=audio=upload_calls=0;transcript.clear();
        assert(FMV_Play(2053,0)==0);
        assert(frames==5 && audio>0);
        // 320x208, 16x16, 1024x512, 32x16, 320x208.
        assert(upload_calls==35+1+256+1+35);
        assert(transcript.find("FMV: envio RGBA concluido")!=std::string::npos);
        assert(transcript.find("FMV: primeiro quadro apresentado")!=std::string::npos);
        assert(transcript.find("BIN playback complete (5 frames")!=std::string::npos);
    }
    frames=0;
    assert(FMV_Play(2053,1)==0 && frames==1);
    disc="invalid.bin";frames=0;
    assert(FMV_Play(2053,0)==0 && frames==0);
    assert(transcript.find("Invalid PS1 frame dimensions")!=std::string::npos);

    // Unequal channels, alpha, row offsets, tails, odd RGB pitch and boundaries.
    check_pattern(320,208,false);
    int before=allocations;
    check_pattern(320,208,true);
    assert(allocations==before); // Same effective RGBA storage; reuse it.
    check_pattern(319,209,false);
    check_pattern(1,1,false);
    check_pattern(1024,512,true);

    disc="fixture.bin";frames=upload_calls=next_row=0;
    fail_upload_at=2;
    int before_draw=draw_calls;
    assert(FMV_Play(2053,0)==-1 && frames==0 && draw_calls==before_draw);
    assert(transcript.find("Upload failed at row 6")!=std::string::npos);
    assert(!s_fmvAudio.isOpen && s_fmvAudio.held.empty());
    check_restored();
    fail_upload_at=0;next_row=0;
    FMV_Shutdown();
    fail_allocation=true;
    assert(FMV_Play(2053,0)==-1 && frames==0 && draw_calls==before_draw);
    assert(s_fmvTexW==0 && s_fmvTexH==0 && s_fmvTexRgba==-1);
    check_restored();
    fail_allocation=false;
    // Stale GL errors are distinguished from a new upload failure.
    gl_error=GL_INVALID_ENUM;
    assert(FMV_Play(2053,1)==0 && frames==1);
    assert(transcript.find("during before FMV upload")!=std::string::npos);
    assert(!UploadPs5VideoFrame(nullptr,320,208,0));
    unsigned char dummy=0;
    assert(!UploadPs5VideoFrame(&dummy,0,208,0));
    assert(!UploadPs5VideoFrame(&dummy,1025,208,0));
    assert(!UploadPs5VideoFrame(&dummy,320,513,0));
    check_restored();
    FMV_Shutdown();
    assert(!s_fmvUploadBuffer && s_fmvUploadBufferSize==0);
    printf("PASS actual FMV/STR/MDEC, 30 movies with XA, 320x208 and 1024x512, RGBA pixels/alpha, <=8KiB transfers, unpack/PBO restoration, storage reuse, allocation/upload errors, recovery, invalid input\n");
}
