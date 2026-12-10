// SPDX-License-Identifier: GPL-3.0-or-later
// Actual FMV and MDEC code with mocked console display/input/audio APIs.
#include <cassert>
#include <cstdint>
#include <string>
#include <type_traits>
#include "../../pc_port/src/fmv/fmv_player.cpp"
#undef printf
static int frames, audio, shader_failure;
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
void GR_SwapWindow() { frames++; }
void GR_InvalidateViewScissorCache() {}

template<typename R,typename... A> R nop(A...) { if constexpr (!std::is_void<R>::value) return R{}; }
template<typename R,typename... A> auto mock(R(*)(A...)) -> R(*)(A...) { return nop<R,A...>; }
#include "gl-mocks.inc"
static void init_mocks() {
    assign_gl_mocks();
    glad_glCreateShader=+[](GLenum)->GLuint{return 1;};
    glad_glCreateProgram=+[]()->GLuint{return 2;};
    glad_glGetShaderiv=+[](GLuint,GLenum,GLint *v){*v=!shader_failure;};
    glad_glGetProgramiv=+[](GLuint,GLenum,GLint *v){*v=1;};
    glad_glGenTextures=+[](GLsizei n,GLuint *v){while(n--)*v++=3;};
    glad_glGenVertexArrays=+[](GLsizei n,GLuint *v){while(n--)*v++=4;};
    glad_glGenBuffers=+[](GLsizei n,GLuint *v){while(n--)*v++=5;};
    glad_glGetIntegerv=+[](GLenum e,GLint *v){*v=e==GL_MAX_TEXTURE_SIZE?4096:0;};
    glad_glGetFloatv=+[](GLenum,GLfloat *v){for(int i=0;i<4;i++)v[i]=0;};
    glad_glTexSubImage2D=+[](GLenum,GLint,GLint,GLint,GLsizei w,GLsizei h,GLenum f,GLenum,const void *v){
        assert(w>0 && h>0 && f==GL_RGB);
        for(int i=0;i<w*h*3;i++)assert(((const unsigned char*)v)[i]==128);
    };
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
        frames=audio=0;transcript.clear();
        assert(FMV_Play(2053,0)==0);
        assert(frames==5 && audio>0);
        assert(transcript.find("FMV: primeiro quadro apresentado")!=std::string::npos);
        assert(transcript.find("BIN playback complete (5 frames")!=std::string::npos);
    }
    frames=0;
    assert(FMV_Play(2053,1)==0 && frames==1);
    disc="invalid.bin";frames=0;
    assert(FMV_Play(2053,0)==0 && frames==0);
    assert(transcript.find("Invalid PS1 frame dimensions")!=std::string::npos);
    FMV_Shutdown();
    printf("PASS actual FMV entry, missing disc, shader failure, 30 repeated movies with XA audio, dimension changes, frame limit, malformed dimensions\n");
}
