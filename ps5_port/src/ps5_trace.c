/* SPDX-License-Identifier: GPL-3.0-or-later
 * PS5 flight recorder. Checkpoints publish only immutable labels and integers.
 * No stdio, unwinding, allocation or locks in the fatal signal path.
 */
#include "ps5_trace.h"
#include "ps5_revision.h"
#include "ps5_journal.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>

extern const char ps5_trace_build_id[];
extern int sceKernelUsleep(unsigned);
/* PsyCross defines open/write/close/rename for PS1 memory cards. Even
 * __real_open would resolve to that implementation under --wrap=open. */
extern FILE *__real_fopen(const char *, const char *);
extern int sceKernelOpen(const char *, int, unsigned short);
extern int sceKernelRename(const char *, const char *);
extern int sceKernelClose(int);
extern ssize_t sceKernelWrite(int, const void *, size_t);
extern ssize_t sceKernelPwrite(int, const void *, size_t, off_t);
extern int sceKernelFsync(int);
#define GET(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define PUT(x,v) __atomic_store_n(&(x),(v),__ATOMIC_RELEASE)
#define INC(x) __atomic_add_fetch(&(x),1,__ATOMIC_RELAXED)
_Static_assert(__atomic_always_lock_free(sizeof(uintptr_t), 0), "Signal recorder needs lock-free words");
enum { HISTORY = 64, SNAPSHOT_SIZE = 256, MAX_LINES = 12000 };
typedef struct {
    unsigned serial, frame;
    int state, step[3], system, buffer, a, b;
    const char *label;
} Event;
static Event recent[HISTORY];
static unsigned cursor, frame, in_fault, stopped, lines;
static int state = -1, step[3], system_id, buffer_id;
static int log_fd = -1, snapshot_fd = -1;
static char log_path[192];
static const char title[] = SH_PS5_BUILD_LABEL ": main entered\n";
static int kept_previous;
static int journal_ready;
static pthread_t owner;
static int world_map=-1, world_room=-1, world_pos[3];
static const off_t snapshot_at = sizeof(title)-1;
static unsigned char alt_stack[96 * 1024] __attribute__((aligned(64)));
static struct sigaction default_action;
static uint64_t start_ms;
static const char *const states[] = {
    "Boot", "KonamiLogo", "KcetLogo", "MovieIntroFadeIn", "AutoLoadSavegame",
    "MovieIntroAlternate", "MovieIntro", "MainMenu", "LoadSavegameScreen",
    "MovieOpening", "MainLoadScreen", "InGame", "MapEvent", "ExitMovie",
    "InventoryScreen", "PaperMapScreen", "SaveScreen", "DebugMoviePlayer",
    "OptionScreen", "LoadStatusScreen", "LoadMapScreen", "Unk15"
};
static const char *state_name(int n) {
    if (n == -1) return "inicializacao";
    return (unsigned)n < sizeof(states)/sizeof(*states) ? states[n] : "fora-da-tabela";
}

static uint64_t now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static uint64_t elapsed(void) {
    uint64_t t = now_ms();
    return t >= start_ms ? t - start_ms : 0;
}
/* Return the length actually written. Never call stdio from a signal. */
static size_t emit(const char *s, size_t n) {
    int fd = GET(log_fd);
    size_t done = 0;
    while (fd >= 0 && done < n) {
        ssize_t sent = sceKernelWrite(fd,s+done,n-done);
        if (sent <= 0 || (size_t)sent > n-done) break;
        done += (size_t)sent;
    }
    return done;
}
static void append_normal(const char *s, size_t n) {
    size_t done = emit(s,n);
    if (done == n || !log_path[0]) return;
    FILE *out = __real_fopen(log_path,"ab");
    if (out) {
        fwrite(s+done,1,n-done,out);
        fclose(out);
    }
}
static void note(const char *msg) {
    if (GET(in_fault)) return;
    char line[640];
    int saved = errno;
    int n = snprintf(line,sizeof(line),"[+%llums] %.585s\n",(unsigned long long)elapsed(),msg);
    if (n > 0 && (size_t)n < sizeof(line)) append_normal(line,(size_t)n);
    errno = saved;
}
void ps5_boot_stage(const char *mode, const char *stage) {
    (void)mode;
    note(stage);
}

/* One producer per checkpoint, interrupted readers never wait for an odd slot. */
void ps5_trace_mark(const char *label, int a, int b) {
    unsigned id = INC(cursor);
    Event *e = &recent[id % HISTORY];
    PUT(e->serial,0);
    PUT(e->frame,GET(frame));
    PUT(e->state,GET(state));
    for (int i = 0; i < 3; ++i) PUT(e->step[i],GET(step[i]));
    PUT(e->system,GET(system_id));
    PUT(e->buffer,GET(buffer_id));
    PUT(e->a,a);
    PUT(e->b,b);
    PUT(e->label,label);
    PUT(e->serial,id);
}
static int read_event(unsigned id, Event *out) {
    Event *e = &recent[id % HISTORY];
    if (!id || GET(e->serial) != id) return 0;
    out->serial = id;
    out->frame = GET(e->frame);
    out->state = GET(e->state);
    for (int i = 0; i < 3; ++i) out->step[i] = GET(e->step[i]);
    out->system = GET(e->system);
    out->buffer = GET(e->buffer);
    out->a = GET(e->a);
    out->b = GET(e->b);
    out->label = GET(e->label);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return GET(e->serial) == id && out->label;
}
static int latest(Event *e) {
    unsigned id = GET(cursor);
    for (unsigned i = 0; i < HISTORY; ++i)
        if (read_event(id-i,e)) return 1;
    return 0;
}
static const char *current_call(void);
static void describe(char *line, size_t cap, const char *tag, const Event *e) {
    snprintf(line,cap,"[%s] #%u quadro=%u estado=%d/%s passos=%d,%d,%d sys=%d buf=%d etapa=%.86s a=%d b=%d funcao=%.72s",
        tag,e->serial,e->frame,e->state,state_name(e->state),e->step[0],e->step[1],
        e->step[2],e->system,e->buffer,e->label,e->a,e->b,current_call());
}
static void checkpoint(const char *tag) {
    Event e;
    char line[320];
    if (!latest(&e)) return;
    unsigned count = INC(lines);
    if (count == MAX_LINES) note("[LIMITE] Historico de rotina cheio. Resumo e falhas continuam ativos.");
    if (count >= MAX_LINES) return;
    describe(line,sizeof(line),tag,&e);
    note(line);
}
void ps5_trace_checkpoint(const char *label, int a, int b) {
    ps5_trace_mark(label,a,b);
    checkpoint("ETAPA");
}
void ps5_trace_state(int next, const int *steps, int sys, int buf) {
    int changed = GET(state) != next || GET(system_id) != sys;
    PUT(state,next);
    PUT(system_id,sys);
    PUT(buffer_id,buf);
    for (int i = 0; i < 3; ++i) {
        changed |= GET(step[i]) != steps[i];
        PUT(step[i],steps[i]);
    }
    if (changed) {
        ps5_trace_mark("mudanca de estado",0,0);
        checkpoint("ESTADO");
    }
}
void ps5_trace_frame(int next, const int *steps, int sys, int buf) {
    INC(frame);
    ps5_trace_state(next,steps,sys,buf);
    ps5_trace_mark("inicio do quadro",0,0);
}
void ps5_trace_problem(const char *reason, int a, int b) {
    char line[384];
    snprintf(line,sizeof(line),"[ALERTA] quadro=%u estado=%s %.200s a=%d b=%d",
             GET(frame),state_name(GET(state)),reason,a,b);
    note(line);
}
void ps5_trace_world(int map, int room, int x, int y, int z) {
    PUT(world_map,map); PUT(world_room,room);
    PUT(world_pos[0],x); PUT(world_pos[1],y); PUT(world_pos[2],z);
}
void ps5_trace_gpu(const char *op, int returned, int a, int b, int critical) {
    /* Driver callbacks can run on a worker; the journal has one writer. */
    if (!journal_ready || GET(owner)!=pthread_self() || GET(in_fault)) return;
    char line[384];
    snprintf(line,sizeof(line),"ms=%llu frame=%u state=%s step=%d,%d,%d sys=%d map=%d room=%d xyz=%d,%d,%d op=%.96s result=%s a=%d b=%d",
        (unsigned long long)elapsed(),GET(frame),state_name(GET(state)),
        GET(step[0]),GET(step[1]),GET(step[2]),GET(system_id),GET(world_map),GET(world_room),
        GET(world_pos[0]),GET(world_pos[1]),GET(world_pos[2]),op,returned?"RETURN":"BEGIN",a,b);
    ps5_journal_record(line,critical);
}

/* Symbol ranges are constructed from this exact link, before conversion to SELF.
 * Only publish a fully checked, immutable map to the signal handler. */
typedef struct { uint32_t first, end, name; } Symbol;
typedef struct { char id[32]; uint32_t anchor, count, bytes, crc; } Index;
static Symbol *symbols;
static const char *names;
static unsigned symbol_count;
static uintptr_t image_base;
static int load_map(void) {
    Index h;
    FILE *f = fopen("/app0/trace.sym","rb");
    if (!f) return 0;
    Symbol *table = NULL;
    if (fread(&h,1,sizeof(h),f) != sizeof(h) || memcmp(h.id,ps5_trace_build_id,32) ||
        !h.count || h.count > 200000 || h.bytes > 16*1024*1024 || h.bytes <= h.count*sizeof(Symbol))
        goto bad;
    table = malloc(h.bytes);
    if (!table || fread(table,1,h.bytes,f) != h.bytes) goto bad;
    uint32_t crc = ~0u;
    const unsigned char *raw = (const unsigned char *)table;
    for (unsigned i=0; i<h.bytes; ++i) {
        crc ^= raw[i];
        for (int j=0; j<8; ++j) crc = (crc >> 1) ^ ((0u-(crc & 1u)) & 0xedb88320u);
    }
    if (~crc != h.crc || raw[h.bytes-1]) goto bad;
    for (unsigned i=0; i<h.count; ++i) {
        if (table[i].first >= table[i].end || (i && table[i].first <= table[i-1].first) ||
            table[i].name >= h.bytes - h.count*sizeof(Symbol)) goto bad;
    }
    fclose(f);
    names = (const char *)(table + h.count);
    image_base = (uintptr_t)ps5_trace_start - h.anchor;
    symbol_count = h.count;
    PUT(symbols,table);
    return 1;
bad:
    free(table);
    fclose(f);
    return 0;
}

/* The title thread is the sole writer. This is a logical stack of selected
 * functions, not an unwind of the faulting thread. No pointer to the interrupted
 * stack is dereferenced, including when the fault was a bad stack pointer. */
enum { CALL_LIMIT = 48 };
static uintptr_t calls[CALL_LIMIT], abort_site;
static unsigned depth;
void __cyg_profile_func_enter(void *fn, void *caller) {
    (void)caller;
    pthread_t thread=GET(owner);
    if (!thread || thread!=pthread_self()) return;
    unsigned d=GET(depth);
    if (d<CALL_LIMIT) PUT(calls[d],(uintptr_t)fn);
    PUT(depth,d+1);
}
void __cyg_profile_func_exit(void *fn, void *caller) {
    (void)caller;
    pthread_t thread=GET(owner);
    if (!thread || thread!=pthread_self()) return;
    unsigned d=GET(depth);
    if (d>CALL_LIMIT) { PUT(depth,d-1); return; }
    /* Reconcile skipped exits (e.g. longjmp) at the next matching return. */
    while (d && GET(calls[d-1])!=(uintptr_t)fn) --d;
    PUT(depth,d ? d-1 : 0);
}

static const Symbol *resolve(uintptr_t pc) {
    Symbol *map=GET(symbols);
    if (!map || pc<image_base || pc-image_base>UINT32_MAX) return NULL;
    uint32_t addr=(uint32_t)(pc-image_base);
    unsigned lo=0, hi=symbol_count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (map[mid].first<=addr) lo=mid+1;
        else hi=mid;
    }
    return lo && addr<map[lo-1].end ? &map[lo-1] : NULL;
}
static const char *current_call(void) {
    unsigned n=GET(depth);
    if (!n) return "-";
    const Symbol *sym=resolve(GET(calls[n>CALL_LIMIT ? CALL_LIMIT-1 : n-1]));
    return sym ? names+sym->name : "?";
}

/* Emit the evidence before considering any ABI-dependent PC candidate. */
static char fatal_text[16384];
static size_t used;
static void literal(const char *s) {
    for (unsigned i=0; i<180 && s[i] && used<sizeof(fatal_text); ++i) fatal_text[used++]=s[i];
}
static void number(uint64_t v, unsigned radix) {
    char d[24];
    unsigned i=0;
    do { d[i++]="0123456789abcdef"[v%radix]; v/=radix; } while (v);
    while (i && used<sizeof(fatal_text)) fatal_text[used++]=d[--i];
}
static void dec(int v) {
    if (v < 0) literal("-");
    number(v<0 ? 0u-(unsigned)v : (unsigned)v,10);
}
static void hex(uintptr_t v) { literal("0x"); number(v,16); }
static void flush_fatal(void) { emit(fatal_text,used); used=0; }

static void candidate(const char *abi, uintptr_t pc) {
    literal(abi); hex(pc);
    const Symbol *sym=resolve(pc);
    if (sym) {
        literal(" eboot+"); hex(pc-image_base);
        literal(" funcao="); literal(names+sym->name);
        literal("+"); hex(pc-image_base-sym->first);
        literal("\n");
        return;
    }
    literal(" sem correspondencia no executavel\n");
}
static void signal_reason(int sig, int code) {
    switch (sig) {
        case SIGSEGV:
            literal("SIGSEGV - acesso invalido a memoria");
            if (code==SEGV_MAPERR) literal(" (endereco nao mapeado)");
            if (code==SEGV_ACCERR) literal(" (permissao de acesso)");
            break;
        case SIGBUS:  literal("SIGBUS - falha de acesso ao barramento ou mapeamento"); break;
        case SIGILL:  literal("SIGILL - instrucao ilegal"); break;
        case SIGFPE:  literal("SIGFPE - excecao aritmetica"); break;
        case SIGABRT: literal("SIGABRT - abort solicitado, verifique ASSERT e ABORT"); break;
        case SIGSYS:  literal("SIGSYS - chamada de sistema invalida ou bloqueada"); break;
        default:      literal("sinal fatal"); break;
    }
}
static void crash(int sig, siginfo_t *info, void *ctx) {
    if (__atomic_exchange_n(&in_fault,1,__ATOMIC_ACQ_REL)) _exit(128+sig);
    int code = info ? info->si_code : 0;
    literal("\n[CRASH] "); signal_reason(sig,code);
    literal(" sinal="); dec(sig); literal(" codigo="); dec(code);
    if (info && (sig==SIGSEGV || sig==SIGBUS || sig==SIGILL || sig==SIGFPE)) {
        literal(" si_addr="); hex((uintptr_t)info->si_addr);
    }
    literal("\n[CONTEXTO] quadro="); number(GET(frame),10);
    literal(" estado="); literal(state_name(GET(state)));
    literal(" passos="); dec(GET(step[0])); literal(","); dec(GET(step[1])); literal(","); dec(GET(step[2]));
    literal(" sys="); dec(GET(system_id)); literal(" buffer="); dec(GET(buffer_id));
    Event e;
    if (latest(&e)) { literal(" ultimo_marco="); literal(e.label); }
    literal("\n");
    flush_fatal();
    literal("[LEITURA] ");
    if (sig==SIGSEGV && info && code==SEGV_MAPERR && (uintptr_t)info->si_addr<4096)
        literal("Endereco proximo de zero. Verificar ponteiro nulo e acesso a campos.");
    else if (sig==SIGSEGV && code==SEGV_ACCERR)
        literal("A protecao da pagina impediu um acesso. Verificar permissoes e limites.");
    else if (sig==SIGABRT)
        literal("O processo pediu para abortar. Procure ASSERT ou ALERTA antes deste bloco.");
    else if (sig==SIGSYS)
        literal("O sistema sinalizou uma chamada de sistema invalida ou indisponivel.");
    else
        literal("A excecao identifica o tipo de falha. O ultimo marco sozinho nao identifica a causa.");
    literal("\n");
    if (GET(abort_site)) candidate("origem do abort=",GET(abort_site));
    unsigned d=GET(depth);
    literal("[PILHA] Funcoes monitoradas da thread principal, da mais interna para a externa\n");
    if (d>CALL_LIMIT) { literal("  limite de profundidade atingido\n"); d=CALL_LIMIT; }
    while (d) candidate("  chamada=",GET(calls[--d]));
    flush_fatal();
    if (ctx) {
        /* The public SDK uses a FreeBSD ucontext. PS5 OpenGL's on-device
         * egl_public_core33_pc_sample also documents a different offset on 6.02.
         * Never use either candidate as a pointer, nor assume this firmware. */
        literal("[PC] Candidatos por layout, confirme com a sequencia abaixo.\n");
        candidate("SDK.rip=", (uintptr_t)((ucontext_t*)ctx)->uc_mcontext.mc_rip);
        uintptr_t native;
        __builtin_memcpy(&native,(const unsigned char*)ctx+224,sizeof(native));
        candidate("PS5.offset224=",native);
        flush_fatal();
    }
    unsigned end=GET(cursor);
    literal("[HISTORICO] Marcos em ordem, incluindo o ultimo iniciado. A thread da falha pode ser outra.\n");
    for (unsigned n=HISTORY; n>0; --n) {
        if (!read_event(end-(n-1),&e)) continue;
        literal("#"); number(e.serial,10); literal(" quadro="); number(e.frame,10);
        literal(" "); literal(state_name(e.state)); literal(" "); dec(e.step[0]);
        literal("/"); dec(e.step[1]); literal("/"); dec(e.step[2]);
        literal(" "); literal(e.label);
        if (e.a || e.b) { literal(" a="); dec(e.a); literal(" b="); dec(e.b); }
        literal("\n");
        if (used > sizeof(fatal_text)-512) flush_fatal();
    }
    literal("[FIM DO CRASH]\n");
    flush_fatal();
    /* Preserve the console's fatal disposition. A raised signal is pending
     * until this handler returns and the thread's signal mask is restored. */
    if (sigaction(sig,&default_action,NULL) != 0 || raise(sig) != 0) _exit(128+sig);
}
static void install_handlers(void) {
    const int signals[] = {SIGSEGV,SIGBUS,SIGILL,SIGFPE,SIGABRT,SIGSYS};
    struct sigaction action = {0};
    stack_t alt = {0};
    alt.ss_sp=alt_stack;
    alt.ss_size=sizeof(alt_stack);
    action.sa_flags=SA_SIGINFO;
    note("[SINAIS] Preparando pilha alternativa");
    if (!sigaltstack(&alt,NULL)) action.sa_flags |= SA_ONSTACK;
    else note("[AVISO] Pilha alternativa indisponivel");
    action.sa_sigaction=crash;
    sigemptyset(&action.sa_mask);
    default_action.sa_handler=SIG_DFL;
    sigemptyset(&default_action.sa_mask);
    unsigned active=0;
    for (unsigned i=0; i<sizeof(signals)/sizeof(*signals); ++i) {
        char stage[64];
        snprintf(stage,sizeof(stage),"[SINAIS] Registrando sinal %d",signals[i]);
        note(stage);
        if (sigaction(signals[i],&action,NULL)) {
            int err=errno;
            ps5_trace_problem("sigaction falhou (sinal, errno)",signals[i],err);
        } else ++active;
    }
    char msg[100];
    snprintf(msg,sizeof(msg),"[SINAIS] %u/6 ativos, pilha alternativa principal=%s",
             active,(action.sa_flags & SA_ONSTACK) ? "sim" : "nao");
    note(msg);
}

/* A fixed-width line near the top stays fresh, even on an uncatchable kill.
 * The independent descriptor has no O_APPEND; it cannot move the append cursor. */
static void snapshot(const char *message) {
    if (snapshot_fd < 0) return;
    char row[SNAPSHOT_SIZE];
    int n=snprintf(row,sizeof(row),"[AMOSTRA +%llums] %s",(unsigned long long)elapsed(),message);
    if (n<0) return;
    if ((size_t)n<sizeof(row)) memset(row+n,' ',sizeof(row)-(size_t)n);
    row[sizeof(row)-1]='\n';
    if (sceKernelPwrite(snapshot_fd,row,sizeof(row),snapshot_at) != sizeof(row)) {
        sceKernelClose(snapshot_fd);
        snapshot_fd=-1;
        note("[AVISO] Amostra periodica indisponivel");
    }
}
static void report_stall(unsigned seq, uint64_t delay, int first) {
    char line[384];
    snprintf(line,sizeof(line),"[SEM PROGRESSO] %llums sem marco novo. Pode ser uma espera ou bloqueio. Nenhum sinal fatal confirmado.",
             (unsigned long long)delay);
    note(line);
    Event e;
    if (read_event(seq,&e)) {
        describe(line,sizeof(line),"ESPERA",&e);
        note(line);
    }
    if (!first) return;
    unsigned d=GET(depth);
    if (d>CALL_LIMIT) d=CALL_LIMIT;
    while (d) {
        uintptr_t pc=GET(calls[--d]);
        const Symbol *sym=resolve(pc);
        snprintf(line,sizeof(line),"[PILHA PRINCIPAL] %p %.150s",(void *)pc,sym ? names+sym->name : "?");
        note(line);
    }
    for (unsigned i=HISTORY; i>0; --i) {
        if (!read_event(seq-(i-1),&e)) continue;
        snprintf(line,sizeof(line),"[ANTES DA ESPERA] #%u quadro=%u %.110s a=%d b=%d",e.serial,e.frame,e.label,e.a,e.b);
        note(line);
    }
}
static void *watchdog(void *unused) {
    (void)unused;
    uint64_t progress=now_ms(), next=0, last_note=0;
    unsigned seq=0, last_frame=0;
    int stalled=0;
    for (;;) {
        sceKernelUsleep(250000);
        if (GET(stopped) || GET(in_fault)) break;
        if (journal_ready) {
            static int sync_warning;
            if (ps5_journal_sync()<0 && !sync_warning++)
                note("[CAIXA] msync assincrono indisponivel; mapeamento permanece compartilhado");
        }
        Event e;
        if (!latest(&e)) continue;
        uint64_t now=now_ms();
        if (e.serial != seq) {
            if (stalled) note("[RETOMADA] Voltou a registrar atividade");
            seq=e.serial;
            progress=now;
            stalled=0;
            char row[320];
            describe(row,sizeof(row),"ATIVO",&e);
            snapshot(row);
        } else if (now-progress>=5000 && (!stalled || now>=next)) {
            report_stall(seq,now-progress,!stalled);
            stalled=1;
            next=now+15000;
        }
        if (now-last_note >= (now-start_ms<120000 ? 2000 : 30000) && e.frame != last_frame) {
            checkpoint("PROGRESSO");
            last_note=now;
            last_frame=e.frame;
        }
    }
    return NULL;
}
void ps5_trace_watch(void) {
    static int running;
    if (running || !log_path[0]) return;
    pthread_t t;
    int err=pthread_create(&t,NULL,watchdog,NULL);
    if (err) { ps5_trace_problem("monitor indisponivel",err,0); return; }
    running=1;
    pthread_detach(t);
    note("[MONITOR] Amostra de 250 ms, aviso apos 5 s sem marco novo");
}
/* The writability check is the first real record. Close it before using
 * time, threads, signals or the symbol map. Never rotate a zero-byte log
 * over a useful previous session, and append if rotation was denied. */
int ps5_trace_begin(const char *root) {
    char path[sizeof(log_path)], prev[192];
    int p=snprintf(path,sizeof(path),"%sboot.log",root);
    int q=snprintf(prev,sizeof(prev),"%sboot.previous.log",root);
    if (p<0 || (size_t)p>=sizeof(path) || q<0 || (size_t)q>=sizeof(prev)) return 0;
    FILE *old=__real_fopen(path,"rb");
    int keep = !old && errno!=ENOENT;
    if (old) {
        int empty=fgetc(old)==EOF && feof(old);
        fclose(old);
        keep = !empty && sceKernelRename(path,prev)!=0;
    }
    FILE *out=__real_fopen(path,keep ? "ab" : "wb");
    if (!out) return 0;
    int ok=(!keep || fputc('\n',out)!=EOF) && fwrite(title,1,sizeof(title)-1,out)==sizeof(title)-1;
    if (fclose(out)!=0 || !ok) return 0;
    memcpy(log_path,path,(size_t)p+1);
    kept_previous=keep;
    return 1;
}
void ps5_trace_start(void) {
    char line[320];
    int fd=sceKernelOpen(log_path,O_WRONLY|O_APPEND,0);
    if (fd>=0) {
        PUT(log_fd,fd);
        /* The sample must never overwrite an older session or the header. */
        if (!kept_previous) {
            char row[SNAPSHOT_SIZE];
            memset(row,' ',sizeof(row));
            row[sizeof(row)-1]='\n';
            if (emit(row,sizeof(row))==sizeof(row))
                snapshot_fd=sceKernelOpen(log_path,O_RDWR,0);
        }
        static const char test[]="[IO] Escrita nativa do PS5 confirmada\n";
        if (emit(test,sizeof(test)-1)!=sizeof(test)-1) {
            PUT(log_fd,-1);
            sceKernelClose(fd);
            if (snapshot_fd>=0) sceKernelClose(snapshot_fd);
            snapshot_fd=-1;
        }
    }
    if (GET(log_fd)<0) {
        snprintf(line,sizeof(line),"\n[IO] Falha na %s nativa (retorno=%d). Usando stdio sem captura de sinais.\n",
                 fd<0 ? "abertura" : "escrita",fd<0 ? fd : -1);
        append_normal(line,strlen(line));
    }
    start_ms=now_ms();
    PUT(owner,pthread_self());
    if (snapshot_fd>=0 && GET(log_fd)>=0) {
        /* Reserve the entire mapped prefix before redirecting stdout or
         * starting other writers. No truncate, and never touch old sessions. */
        char blank[512];
        memset(blank,' ',sizeof(blank)); blank[sizeof(blank)-1]='\n';
        size_t at=sizeof(title)-1+SNAPSHOT_SIZE;
        int complete=1;
        while(at<SH_JOURNAL_END) {
            size_t n=SH_JOURNAL_END-at;
            if(n>sizeof(blank)) n=sizeof(blank);
            blank[n-1]='\n';
            if(emit(blank,n)!=n) { complete=0; break; }
            at+=n;
        }
        if(complete) {
            int mapped=ps5_journal_open(snapshot_fd);
            journal_ready=1;
            note(mapped?"[CAIXA] 256 registros compartilhados no inicio deste log; ordenar por seq; checksum detecta escrita incompleta":
                        "[CAIXA] mmap indisponivel; modo alternativo grava limites de quadro/swap por pwrite");
        } else note("[CAIXA] Reserva incompleta; historico e sinais continuam ativos");
    }
    /* The GL SDK used to send the useful GPU/EGL errors to a different file.
     * Append (never truncate) to the native log; unbuffered for sudden kills. */
    int stdout_ok=freopen(log_path,"a",stdout)!=NULL;
    if(stdout_ok) setvbuf(stdout,NULL,_IONBF,0);
    int stderr_ok=freopen(log_path,"a",stderr)!=NULL;
    if(stderr_ok) setvbuf(stderr,NULL,_IONBF,0);
    snprintf(line,sizeof(line),"[DRIVER] stdout=%s stderr=%s destino=boot.log; mensagens anteriores ao main em /download0/ps5-opengl.log",
             stdout_ok?"integrado":"falhou",stderr_ok?"integrado":"falhou");
    note(line);
    if (kept_previous) note("[AVISO] Sessao anterior mantida acima");
    if (snapshot_fd>=0) snapshot("inicializacao");
    else note("[AVISO] Sem amostra fixa. Historico de progresso habilitado.");
    snprintf(line,sizeof(line),"[SESSAO] build=%.32s perfil_padrao=%dx%d@%d inicio=%lld arquivo=%s",
             ps5_trace_build_id,SH_PS5_DISPLAY_WIDTH,SH_PS5_DISPLAY_HEIGHT,SH_PS5_DISPLAY_FPS,
             (long long)time(NULL),log_path);
    note(line);
    ps5_trace_mark("instalacao do diagnostico",0,0);
    if (GET(log_fd)>=0) {
        note("[DIAGNOSTICO] Instalando captura de sinais");
        install_handlers();
    }
    note("[DIAGNOSTICO] Sem CRASH ou SAIDA, a amostra indica apenas a ultima atividade observada.");
    note("[DIAGNOSTICO] BEGIN sem RETURN delimita chamada interrompida; GPU e assincrona. Kill do sistema pode nao entregar sinal. Nao prova causa.");
    note(load_map() ? "[SIMBOLOS] Mapa conferido para esta compilacao" :
                      "[SIMBOLOS] trace.sym ausente, invalido ou de outra compilacao");
    snprintf(line,sizeof(line),"[ANCORA] ps5_trace_start=%p",(void*)(uintptr_t)ps5_trace_start);
    note(line);
}
void ps5_trace_finish(const char *reason, int status) {
    if (__atomic_exchange_n(&stopped,1,__ATOMIC_ACQ_REL)) return;
    char row[256];
    snprintf(row,sizeof(row),"[SAIDA] %s codigo=%d quadro=%u estado=%s",reason,status,GET(frame),state_name(GET(state)));
    note(row);
    if (GET(log_fd)>=0) sceKernelFsync(GET(log_fd));
}
void ps5_trace_assert(const char *function, const char *file, int line, const char *expr) {
    char msg[560];
    snprintf(msg,sizeof(msg),"[ASSERT] %.96s em %.160s:%d expressao=%.210s",
             function ? function : "?",file ? file : "?",line,expr ? expr : "?");
    note(msg);
}
void __real_abort(void) __attribute__((noreturn));
void __wrap_abort(void) {
    if (!GET(in_fault) && log_fd>=0) {
        PUT(abort_site,(uintptr_t)__builtin_return_address(0)-1);
        static const char msg[]="[ABORT] abort() solicitado\n";
        emit(msg,sizeof(msg)-1);
    }
    __real_abort();
}
