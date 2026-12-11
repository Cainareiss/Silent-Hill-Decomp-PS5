// Real SDL audio core + real PS5 driver, only sceAudioOut hardware calls mocked.
#include <SDL.h>
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
static SDL_atomic_t outputs, audible, callbacks;
static uint32_t hardware_frames;
static int opens, closes, refuse_open;
int32_t sceAudioOutInit(void){return 0;}
int32_t sceAudioOutOpen(int32_t user,int32_t type,int32_t index,uint32_t len,uint32_t hz,uint32_t format){
    assert(user==0xff && type==0 && index==0 && hz==48000 && format==1);
    assert(len>=256 && len<=2048);hardware_frames=len;
    if(refuse_open)return -1;
    ++opens;return 17;
}
int32_t sceAudioOutOutput(int32_t handle,const void*buffer){
    assert(handle==17 && buffer);
    const int16_t* samples=buffer;int nonzero=0;
    for(uint32_t i=0;i<hardware_frames;++i){
        if(samples[i*2])nonzero=1;
        assert(abs(samples[i*2]+samples[i*2+1])<=2);
    }
    SDL_AtomicAdd(&outputs,1);SDL_AtomicAdd(&audible,nonzero);
    SDL_Delay(2);return 0;
}
int32_t sceAudioOutClose(int32_t handle){assert(handle==17);++closes;return 0;}
static void mix(void*user,Uint8*stream,int bytes){
    (void)user;static unsigned phase;
    int16_t* out=(int16_t*)stream;
    assert(bytes>0 && bytes%4==0);
    for(int i=0;i<bytes/4;++i){int16_t v=(int16_t)(sin(phase++*6.283185307179586*440/44100)*12000);out[i*2]=v;out[i*2+1]=-v;}
    SDL_AtomicAdd(&callbacks,1);
}
int main(void){
    SDL_SetHint(SDL_HINT_AUDIODRIVER,"ps5");
    assert(SDL_InitSubSystem(SDL_INIT_AUDIO)==0);
    assert(!strcmp(SDL_GetCurrentAudioDriver(),"ps5"));
    SDL_AudioSpec wanted={0},actual={0};
    wanted.freq=44100;wanted.format=AUDIO_S16SYS;wanted.channels=2;
    wanted.samples=1024;wanted.callback=mix;
    SDL_AudioDeviceID device=SDL_OpenAudioDevice(NULL,0,&wanted,&actual,0);
    assert(device && actual.freq==44100 && actual.channels==2 && actual.format==AUDIO_S16SYS);
    SDL_PauseAudioDevice(device,0);
    Uint64 until=SDL_GetTicks64()+2000;
    while(SDL_AtomicGet(&audible)<8 && SDL_GetTicks64()<until)SDL_Delay(2);
    SDL_CloseAudioDevice(device);
    assert(opens==1 && closes==1 && SDL_AtomicGet(&callbacks)>0 && SDL_AtomicGet(&audible)>=8);
    refuse_open=1;
    assert(!SDL_OpenAudioDevice(NULL,0,&wanted,&actual,0));
    assert(strstr(SDL_GetError(),"sceAudioOutOpen"));
    SDL_Quit();
    printf("native audio contract: 44100 Hz mix -> 48000 Hz stereo, %d audible buffers, clean close and open failure passed\n",SDL_AtomicGet(&audible));
}
