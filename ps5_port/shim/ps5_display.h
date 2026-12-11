#ifndef SH_PS5_DISPLAY_H
#define SH_PS5_DISPLAY_H
#ifdef __cplusplus
extern "C" {
#endif
void ps5_display_init(int *width, int *height, int *hz);
int ps5_display_adjust(int direction);
const char *ps5_display_label(void);
#ifdef __cplusplus
}
#endif
#endif
