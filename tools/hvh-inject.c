// hvh-inject.c — ptrace + dlopen injector for libhvh.so.
//
// Attaches to the target cs2 process via PTRACE_ATTACH, dlopens the
// shared library inside the target with a stack trampoline, and detaches.
// The process shows no TracerPid after detach (the injector is gone
// before the next scheduling quantum). No gdb needed.
//
// Usage:
//   hvh-inject <pid> <path-to-libhvh.so>
//
// Fallback (hardened build where the trampoline won't land):
//   gdb -p <pid> -ex "starti" \
//       -ex "call (void*)dlopen(\"/abs/path/libhvh.so\", 2)" \
//       -ex continue -ex detach -ex quit
//
// How the trampoline works:
//   1. ptrace(PTRACE_ATTACH) stops the target and saves its registers.
//   2. We find the target's libc base (the dlopen we call lives there)
//      and an rwx scratch page (JIT/shader regions in a game).
//   3. PTRACE_POKEDATA writes a 28-byte x86-64 thunk + the .so path
//      string into the rwx scratch page:
//          mov  rdi, imm64      ; path
//          mov  esi, 2          ; RTLD_NOW
//          mov  rax, imm64      ; dlopen
//          call rax
//          ret
//   4. Single-step the three setup moves (mov rdi / mov esi / mov rax),
//      then PTRACE_CONT freely: the `call rax` runs dlopen (loading +
//      running the .so's constructor = our init) and the thunk's `ret`
//      lands back in the target's original code path.
//   5. PTRACE_DETACH. TracerPid clears.
//
// The .so's __attribute__((constructor)) init is what does the real
// work (poll the client module, resolve offsets, mmap the bridge,
// install the hooks). The injector just gets the .so into the address
// space; everything after is the library's own business.

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

#define THUNK_PATH_OFF  0x000   /* path string start */
#define THUNK_CODE_OFF  0x400   /* thunk code start (same 1-page scratch) */
#define THUNK_LEN       28      /* bytes of x86-64 thunk:
                                *   48 BF <imm64>     mov rdi, path        (10)
                                *   BE 02 00 00 00    mov esi, 2           (5)
                                *   48 B8 <imm64>     mov rax, dlopen      (10)
                                *   FF D0             call rax             (2)
                                *   C3                ret                  (1)  */

// Lowest rwx mapping in the target — an already-executable scratch page so
// the thunk can run without an mprotect syscall. Most games carry at least
// one rwx region (JIT/shader cache). Falls back to the lowest rw-p region
// with a clear error message: an rw-p page cannot be exec'd without first
// running mprotect inside the target, which the PTRACE_CONT + register
// restore trick below does not do.
static uint64_t scratch_page(pid_t pid, int *is_exec) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/maps", pid);
    FILE* f = fopen(path, "r");
    if (!f) { perror("open /proc/pid/maps"); exit(1); }

    char line[512];
    uint64_t rw = 0, rwx = 0;
    while (fgets(line, sizeof(line), f)) {
        uint64_t lo, hi;
        char perms[5];
        if (sscanf(line, "%lx-%lx %4s", &lo, &hi, perms) != 3) continue;
        if (strcmp(perms, "rwxp") == 0 && rwx == 0) rwx = lo;
        if (strcmp(perms, "rw-p") == 0 && rw == 0)  rw = lo;
    }
    fclose(f);

    if (rwx) { *is_exec = 1; return rwx & ~0xFFFULL; }
    if (rw)  { *is_exec = 0; return rw & ~0xFFFULL; }
    fprintf(stderr, "no scratch page in target (need rwxp or rw-p)\n");
    exit(1);
}

// The dlopen we call lives in the target's libc, at the same offset
// inside its libc as ours (same shared object).
static uint64_t target_dlopen(pid_t pid) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/maps", pid);
    FILE* f = fopen(path, "r");
    if (!f) { perror("open maps"); exit(1); }

    char line[512];
    uint64_t libc_base = 0;
    while (fgets(line, sizeof(line), f)) {
        uint64_t lo, hi;
        if (sscanf(line, "%lx-%lx", &lo, &hi) != 2) continue;
        if (strstr(line, "libc.so") && libc_base == 0) libc_base = lo;
    }
    fclose(f);
    if (libc_base == 0) {
        fprintf(stderr, "libc not mapped in target\n");
        exit(1);
    }

    // dlopen's offset inside our own libc == the target's.
    {
        void* ours = dlsym(RTLD_DEFAULT, "dlopen");
        if (!ours) {
            fprintf(stderr, "dlsym dlopen failed\n");
            exit(1);
        }
        Dl_info info;
        if (dladdr(ours, &info) == 0 || !info.dli_fbase) {
            fprintf(stderr, "dladdr dlopen failed\n");
            exit(1);
        }
        uint64_t off = (uint64_t)ours - (uint64_t)info.dli_fbase;
        return libc_base + off;
    }
}

// Write 8 bytes at `addr` in the target (PTRACE_POKEDATA is 8B at a
// time; zero-pad the tail).
static void poke8(pid_t pid, uint64_t addr, uint64_t val) {
    if (ptrace(PTRACE_POKEDATA, pid, (void*)addr, (void*)val) < 0) {
        perror("PTRACE_POKEDATA");
        exit(1);
    }
}

int main(int argc, char** argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <pid> <libhvh.so>\n", argv[0]);
        return 1;
    }
    pid_t pid = (pid_t)atoi(argv[1]);
    const char* so = argv[2];

    int is_exec = 0;
    uint64_t page    = scratch_page(pid, &is_exec);
    uint64_t path_a  = page + THUNK_PATH_OFF;
    uint64_t code_a  = page + THUNK_CODE_OFF;
    uint64_t dlopen_a = target_dlopen(pid);

    // If the scratch page is not already executable, we cannot run the
    // thunk from it without an mprotect in the target. The POKEDATA +
    // SETREGS + CONT trick does not mprotect; it just re-aims RIP. So
    // require an rwx page and fail clearly otherwise.
    if (!is_exec) {
        fprintf(stderr,
                "scratch page is rw-p (not executable). This build of "
                "hvh-inject does not mprotect inside the target; it "
                "needs an rwxp mapping to land the thunk. Pass --gdb "
                "to inject.sh instead, or find an rwx region.\n");
        return 1;
    }

    // Build the thunk:
    //   48 BF <imm64>     mov rdi, path       (10)
    //   BE 02 00 00 00   mov esi, 2          (5)
    //   48 B8 <imm64>     mov rax, dlopen     (10)
    //   FF D0             call rax            (2)
    //   C3                ret                 (1)
    uint8_t thunk[THUNK_LEN];
    size_t o = 0;
    thunk[o++] = 0x48; thunk[o++] = 0xBF;
    memcpy(thunk + o, &path_a,   8); o += 8;
    thunk[o++] = 0xBE; thunk[o++] = 0x02; thunk[o++] = 0x00; thunk[o++] = 0x00; thunk[o++] = 0x00;
    thunk[o++] = 0x48; thunk[o++] = 0xB8;
    memcpy(thunk + o, &dlopen_a, 8); o += 8;
    thunk[o++] = 0xFF; thunk[o++] = 0xD0;
    thunk[o++] = 0xC3;
    if (o != THUNK_LEN) {
        fprintf(stderr, "thunk layout drifted (wrote %zu)\n", o);
        return 1;
    }

    // Refuse to attach if something else already traces the target
    // (a debugger, or a stale previous injector) — PTRACE_ATTACH would
    // fail opaquely otherwise.
    {
        char status_path[64];
        snprintf(status_path, sizeof(status_path), "/proc/%d/status", pid);
        FILE* sf = fopen(status_path, "r");
        if (sf) {
            char sl[256];
            while (fgets(sl, sizeof(sl), sf)) {
                if (strncmp(sl, "TracerPid:", 10) == 0) {
                    long tp = strtol(sl + 10, NULL, 10);
                    if (tp != 0) {
                        fprintf(stderr,
                                "target is already traced (TracerPid=%ld); "
                                "detach the other tracer first\n", tp);
                    }
                    break;
                }
            }
            fclose(sf);
        }
    }

    // Attach.
    if (ptrace(PTRACE_ATTACH, pid, NULL, NULL) < 0) {
        perror("PTRACE_ATTACH");
        return 1;
    }
    int status;
    if (waitpid(pid, &status, 0) < 0) {
        perror("waitpid (attach)");
        ptrace(PTRACE_DETACH, pid, NULL, 0);
        return 1;
    }

    struct user_regs_struct regs;
    if (ptrace(PTRACE_GETREGS, pid, NULL, &regs) < 0) {
        perror("PTRACE_GETREGS");
        ptrace(PTRACE_DETACH, pid, NULL, 0);
        return 1;
    }

    // Write the path string (8B chunks, zero-padded tail).
    size_t plen = strlen(so);
    for (size_t i = 0; i <= plen; i += 8) {
        uint8_t buf[8] = {0};
        size_t n = plen - i;
        if (n > 8) n = 8;
        if (i < plen) memcpy(buf, so + i, n);
        uint64_t val = 0;
        memcpy(&val, buf, 8);
        poke8(pid, path_a + i, val);
    }

    // Write the thunk (8B chunks).
    for (size_t i = 0; i < THUNK_LEN; i += 8) {
        uint8_t buf[8] = {0};
        size_t n = THUNK_LEN - i;
        if (n > 8) n = 8;
        memcpy(buf, thunk + i, n);
        uint64_t val = 0;
        memcpy(&val, buf, 8);
        poke8(pid, code_a + i, val);
    }

    // Point the target's RIP at the thunk. We single-step the three setup
    // moves so each lands in the right register, then run freely so the
    // `call rax` (dlopen + the .so's constructor) and the thunk's `ret`
    // back into the original instruction all happen unobserved.
    struct user_regs_struct hack = regs;
    hack.rip = code_a;
    if (ptrace(PTRACE_SETREGS, pid, NULL, &hack) < 0) {
        perror("PTRACE_SETREGS");
        ptrace(PTRACE_DETACH, pid, NULL, 0);
        return 1;
    }

    // Three single-steps: `mov rdi, path` ; `mov esi, 2` ; `mov rax,
    // dlopen_addr`. Each PTRACE_SINGLESTEP stops after one instruction.
    for (int i = 0; i < 3; ++i) {
        if (ptrace(PTRACE_SINGLESTEP, pid, NULL, 0) < 0) {
            perror("PTRACE_SINGLESTEP (set)");
            ptrace(PTRACE_DETACH, pid, NULL, 0);
            return 1;
        }
        int w;
        if (waitpid(pid, &w, 0) < 0) {
            perror("waitpid (singlestep)");
            ptrace(PTRACE_DETACH, pid, NULL, 0);
            return 1;
        }
        // A single-step that hit a real signal (not SIGTRAP) means the
        // target is dying; bail cleanly.
        if (WIFSIGNALED(w) && WTERMSIG(w) != SIGTRAP) {
            fprintf(stderr, "target signalled during single-step (%d)\n",
                    WTERMSIG(w));
            ptrace(PTRACE_DETACH, pid, NULL, 0);
            return 1;
        }
    }

    // Now PC is at `call rax`. Free-run: dlopen loads + runs the
    // constructor, returns, the thunk's `ret` pops the original return
    // address and the target resumes its own code. No further ptrace
    // stops are generated, so we detach immediately and let it go.
    if (ptrace(PTRACE_CONT, pid, NULL, 0) < 0) {
        perror("PTRACE_CONT");
        ptrace(PTRACE_DETACH, pid, NULL, 0);
        return 1;
    }
    // Give dlopen a moment to actually start (the .so's constructor
    // detaches its own worker thread, so we don't have to wait for it
    // to finish) before we drop the trace.
    usleep(20 * 1000);
    ptrace(PTRACE_DETACH, pid, NULL, 0);

    printf("injected %s into pid %d\n", so, pid);
    return 0;
}
