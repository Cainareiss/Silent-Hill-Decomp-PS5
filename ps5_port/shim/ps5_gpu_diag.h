#ifndef SH_PS5_GPU_DIAG_H
#define SH_PS5_GPU_DIAG_H
#ifdef __cplusplus
extern "C" {
#endif
void ps5_gpu_diag_install(void);
void ps5_gpu_present_begin(int render_w, int render_h, int present_w, int present_h);
void ps5_gpu_present_end(void);
void ps5_gl_upload_packed_rg(unsigned texture,int x,int y,int w,int h,const void *pixels);
#ifdef __cplusplus
}
#endif
#endif
