#ifndef SH_PS5_TRACE_H
#define SH_PS5_TRACE_H

#ifdef __cplusplus
extern "C" {
#endif
int ps5_trace_begin(const char *root);
void ps5_trace_start(void);
void ps5_trace_watch(void);
void ps5_trace_finish(const char *reason, int status);
void ps5_trace_frame(int state, const int *steps, int system, int buffer);
void ps5_trace_state(int state, const int *steps, int system, int buffer);
/* The ring retains the label pointer. Only static string literals are valid. */
void ps5_trace_mark(const char *label, int a, int b);
/* Persist a transition immediately, even if the process dies before sampling. */
void ps5_trace_checkpoint(const char *label, int a, int b);
void ps5_trace_problem(const char *reason, int a, int b);
/* Durable rendering boundaries; no GL queries, locks or heap allocations. */
void ps5_trace_gpu(const char *operation, int returned, int a, int b, int critical);
void ps5_trace_world(int map, int room, int x, int y, int z);
void ps5_trace_assert(const char *function, const char *file, int line, const char *expr);
#ifdef __cplusplus
}
#endif
#ifdef __PROSPERO__
#define SH_MARK(label) ps5_trace_mark("" label, 0, 0)
#define SH_VALUES(label,a,b) ps5_trace_mark("" label, (int)(a), (int)(b))
#else
#define SH_MARK(label) ((void)0)
#define SH_VALUES(label,a,b) ((void)0)
#endif
#endif
