// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/module_fork.h"
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <vector>

namespace {

// The libraries whose code from fork() to its exec was read (disassembled, Task 8C, 2026-12-17), by FNV-1a 64 over the
// file and its size. Each child sets its process group, moves and closes descriptors, prints into a buffer on its
// stack, changes folder, and execs a shell or ffmpeg, else _exit()s: nothing written but its own stack, which the
// parent gets back. Not here, as they do more in the child: AirPlay's (setenv), StreamRTSP's supervisor (setenv), Helm's
// and Vial's JUCE (exit() when an exec fails), Osirus's (no exec: the child runs its emulator).
struct Read {
    uint64_t identity, size;
};
constexpr std::array<Read, 2> read_libraries {{
    {0x4bf44ebe4d66c281ull, 208424}, // Webstream 0.5.1's dsp.so: its daemon, a stream's command, a download
    {0xf9cec66ea18fc105ull, 111552}, // Radio Garden 0.3.0's dsp.so: a stream's ffmpeg
}};

std::mutex read_lock;
std::vector<Read> read_more; // the tests' (forks_read())

// The load addresses of the libraries found read, as dladdr() gives them; read on any thread without a lock.
std::array<std::atomic<const void*>, 32> trusted {};
std::atomic<unsigned> trusted_count {0};
std::atomic<unsigned> shared_count {0};

bool content_of(const std::string& file, Read& out) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    uint64_t hash = 0xcbf29ce484222325ull, size = 0;
    char chunk[65536];
    while (in.read(chunk, sizeof chunk) || in.gcount() > 0) {
        const auto got = size_t(in.gcount());
        for (size_t n = 0; n < got; ++n) hash = (hash ^ uint8_t(chunk[n])) * 0x100000001b3ull;
        size += got;
    }
    out = {hash, size};
    return true;
}

bool trusted_base(const void* base) {
    const unsigned count = std::min<unsigned>(trusted_count.load(std::memory_order_acquire), unsigned(trusted.size()));
    for (unsigned n = 0; n < count; ++n)
        if (trusted[n].load(std::memory_order_relaxed) == base) return true;
    return false;
}

// The C library's own fork(), past Melodee's (which is named fork in Melodee's build).
pid_t libc_fork() {
    using Fork = pid_t (*)();
    static const Fork found = reinterpret_cast<Fork>(dlsym(RTLD_NEXT, "fork"));
    if (!found) {
        errno = ENOSYS;
        return -1;
    }
    return found();
}

#if defined(__aarch64__)
// The top of the calling thread's stack: where its first frame starts, nothing of the C library's above it that the
// parent's other threads may write (its thread's descriptor, its thread-local variables, the environment). The first
// thread's: where the C library's start left it; another's: below its descriptor, which the C library puts at the top
// of the thread's stack, the size it tells its debugger. 0: not known.
extern "C" void* __libc_stack_end;
uintptr_t stack_top() {
    if (getpid() == pid_t(syscall(SYS_gettid))) return uintptr_t(__libc_stack_end);
    static const auto* descriptor = static_cast<const uint32_t*>(dlsym(RTLD_DEFAULT, "_thread_db_sizeof_pthread"));
    pthread_attr_t attributes;
    void* bottom = nullptr;
    size_t size = 0;
    if (!descriptor || pthread_getattr_np(pthread_self(), &attributes) != 0) return 0;
    const bool known = pthread_attr_getstack(&attributes, &bottom, &size) == 0;
    pthread_attr_destroy(&attributes);
    const auto thread = uintptr_t(__builtin_thread_pointer()); // just past its descriptor
    if (!known || thread <= uintptr_t(bottom) + *descriptor || thread > uintptr_t(bottom) + size) return 0;
    return thread - *descriptor;
}

// A signal's action as the kernel takes it (rt_sigaction).
struct KernelAction {
    void* handler;
    unsigned long flags;
    void* restorer;
    uint64_t mask;
};
#endif

} // namespace

#if defined(__aarch64__)
// long melodee_clone_kept(void* keep, uintptr_t top, uintptr_t room): this thread's stack from here up to `top` (at
// most `room` bytes, else -ENOMEM and nothing done) copied to `keep`; then clone(CLONE_VM | CLONE_VFORK | SIGCHLD) on
// this same stack. The child returns 0 at once. The parent, back once the child has exec'd or ended, copies the stack
// back from `keep` (nothing above this routine's stack pointer is used meanwhile: its registers alone) and returns the
// child's pid, or -errno. The kernel keeps every register but x0 across the call, in either task.
asm(R"(
    .text
    .p2align 4
    .type melodee_clone_kept, %function
melodee_clone_kept:
    mov x9, sp
    sub x10, x1, x9
    bic x10, x10, #15
    cmp x10, x2
    b.hi 3f
    mov x11, x9
    mov x12, x0
    mov x13, x10
1:  cbz x13, 2f
    ldp x14, x15, [x11], #16
    stp x14, x15, [x12], #16
    sub x13, x13, #16
    b 1b
2:  mov x12, x0
    mov x0, #0x4111
    mov x1, #0
    mov x2, #0
    mov x3, #0
    mov x4, #0
    mov x8, #220
    svc #0
    cbz x0, 5f
    mov x11, x12
    mov x13, x9
4:  cbz x10, 5f
    ldp x14, x15, [x11], #16
    stp x14, x15, [x13], #16
    sub x10, x10, #16
    b 4b
5:  ret
3:  mov x0, #-12
    ret
    .size melodee_clone_kept, .-melodee_clone_kept
)");
extern "C" long melodee_clone_kept(void* keep, uintptr_t top, uintptr_t room) __attribute__((returns_twice));
#endif

namespace schwung {

void trust_forks(const void* inside, const std::string& file) {
    std::vector<Read> candidates(read_libraries.begin(), read_libraries.end());
    {
        std::lock_guard<std::mutex> held(read_lock);
        candidates.insert(candidates.end(), read_more.begin(), read_more.end());
    }
    std::error_code e;
    const auto size = std::filesystem::file_size(file, e);
    bool sized = false; // a file of no size read is not read through
    for (const auto& r : candidates) sized = sized || (!e && r.size == size);
    Read content {};
    if (!inside || !sized || !content_of(file, content)) return;
    bool read = false;
    for (const auto& r : candidates) read = read || (r.identity == content.identity && r.size == content.size);
    Dl_info info {};
    if (!read || !dladdr(inside, &info) || !info.dli_fbase || trusted_base(info.dli_fbase)) return;
    std::lock_guard<std::mutex> held(read_lock);
    const unsigned at = trusted_count.load(std::memory_order_relaxed);
    if (at >= trusted.size()) return; // more builds read than Melodee keeps: their forks plain, as before
    trusted[at].store(info.dli_fbase, std::memory_order_relaxed);
    trusted_count.store(at + 1, std::memory_order_release);
}

void forks_read(const std::string& file) {
    Read content {};
    if (!content_of(file, content)) return;
    std::lock_guard<std::mutex> held(read_lock);
    read_more.push_back(content);
}

pid_t shared_fork() {
#if defined(__aarch64__)
    constexpr uintptr_t most_kept = 1u << 20; // a deeper stack than this: a plain fork
    const uintptr_t top = stack_top(), here = uintptr_t(__builtin_frame_address(0));
    if (!top || here >= top || top - here > most_kept) return libc_fork();
    const uintptr_t room = top - here + 4096; // and this function's frame, below where it stands
    void* keep = std::malloc(room);
    if (!keep) return libc_fork();
    // No signal handled while the child runs on the parent's memory: every one held, in the child each handled one
    // back to its default before it runs on (as posix_spawn() does), the mask as it was.
    uint64_t all = ~0ull, was = 0;
    syscall(SYS_rt_sigprocmask, SIG_SETMASK, &all, &was, sizeof all);
    const int errno_was = errno;
    const long pid = melodee_clone_kept(keep, top, room);
    if (pid == 0) {
        for (long s = 1; s <= 64; ++s) {
            KernelAction now {};
            if (syscall(SYS_rt_sigaction, s, nullptr, &now, sizeof(uint64_t)) != 0) continue;
            if (now.handler == reinterpret_cast<void*>(SIG_DFL) || now.handler == reinterpret_cast<void*>(SIG_IGN)) continue;
            const KernelAction plain {};
            syscall(SYS_rt_sigaction, s, &plain, nullptr, sizeof(uint64_t));
        }
        syscall(SYS_rt_sigprocmask, SIG_SETMASK, &was, nullptr, sizeof was);
        return 0;
    }
    syscall(SYS_rt_sigprocmask, SIG_SETMASK, &was, nullptr, sizeof was);
    std::free(keep);
    if (pid == -ENOMEM) return libc_fork(); // the stack grew past what was kept for it
    if (pid < 0) {
        errno = int(-pid);
        return -1;
    }
    errno = errno_was; // the child's writes to it were the parent's thread's
    shared_count.fetch_add(1, std::memory_order_relaxed);
    return pid_t(pid);
#else
    return libc_fork();
#endif
}

unsigned shared_forks() { return shared_count.load(std::memory_order_relaxed); }

} // namespace schwung

extern "C" pid_t melodee_module_fork(void) {
    Dl_info info {};
    const void* caller = __builtin_extract_return_addr(__builtin_return_address(0));
    if (dladdr(caller, &info) && info.dli_fbase && trusted_base(info.dli_fbase)) return schwung::shared_fork();
    return libc_fork();
}

extern "C" pid_t melodee_page_fork(void) { return schwung::shared_fork(); }

extern "C" int melodee_child_setuid(uid_t uid) { return int(syscall(SYS_setuid, uid)); }
extern "C" int melodee_child_setgid(gid_t gid) { return int(syscall(SYS_setgid, gid)); }
