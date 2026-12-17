// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/module_fork.h"
#include "melodee/schwung/module_host.h"
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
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

// Why a fork was not shared, as said once a module's library (on stderr).
enum class Plain : uint8_t { Shared, NotRead, NoStack, Deep, NoRoom };
const char* why_plain(Plain why) {
    switch (why) {
    case Plain::NotRead: return "its library is not one Melodee read";
    case Plain::NoStack: return "the stack of the thread it forks on is not known";
    case Plain::Deep: return "it forks more than 1 MB down its thread's stack";
    case Plain::NoRoom: return "no memory to keep its thread's stack";
    case Plain::Shared: break;
    }
    return "";
}

// Each module's library opened (trust_forks()): where it is loaded, as dladdr() gives it, its module's name, whether its
// forks are shared, and what was said of them: its first shared fork, its first plain one and why. Read on any thread
// without a lock; `base` is set last.
struct Library {
    std::atomic<const void*> base {nullptr};
    std::array<char, 64> name {};
    std::atomic<bool> shared {false};
    std::atomic<uint8_t> said {0}, due {0}; // a bit each: said_shared, said_plain
    std::atomic<Plain> why {Plain::Shared};
};
constexpr uint8_t said_shared = 1, said_plain = 2;
std::array<Library, 32> libraries;
std::atomic<unsigned> library_count {0};
std::atomic<unsigned> shared_count {0};
std::atomic<unsigned> notes_due {0};

Library* library_at(const void* base) {
    const unsigned count = std::min<unsigned>(library_count.load(std::memory_order_acquire), unsigned(libraries.size()));
    for (unsigned n = 0; n < count; ++n)
        if (libraries[n].base.load(std::memory_order_acquire) == base) return &libraries[n];
    return nullptr;
}

void say(const Library& library, uint8_t what) {
    const int errno_was = errno;
    if (what == said_shared)
        std::fprintf(stderr, "schwung: %s forks shared: its library is one Melodee read\n", library.name.data());
    else
        std::fprintf(stderr, "schwung: %s forks with the C library's fork: %s\n", library.name.data(),
                     why_plain(library.why.load(std::memory_order_relaxed)));
    errno = errno_was;
}

// What forks on an audio thread did, said by a thread of its own a moment later (started with the first library).
void say_due() {
    const unsigned count = std::min<unsigned>(library_count.load(std::memory_order_acquire), unsigned(libraries.size()));
    for (unsigned n = 0; n < count; ++n) {
        const uint8_t due = libraries[n].due.exchange(0, std::memory_order_acq_rel);
        for (const uint8_t what : {said_shared, said_plain})
            if (due & what) {
                say(libraries[n], what);
                notes_due.fetch_sub(1, std::memory_order_acq_rel);
            }
    }
}

// Once a library's first shared fork, once its first plain one: said at once, or, on a thread that plays modules
// (schwung::plays_modules(): it may not write to stderr), by say_due()'s thread. Never in the child: the caller is the
// parent, before a plain fork or after a shared child has exec'd. Allocates nothing, locks nothing.
void note(Library& library, uint8_t what, Plain why = Plain::Shared) {
    if (library.said.fetch_or(what, std::memory_order_acq_rel) & what) return;
    if (what == said_plain) library.why.store(why, std::memory_order_relaxed);
    if (!schwung::plays_modules()) { say(library, what); return; }
    notes_due.fetch_add(1, std::memory_order_acq_rel);
    library.due.fetch_or(what, std::memory_order_release);
}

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
// thread's: where the C library's start left it; another's: its descriptor (pthread_self()), which the C library puts
// at the top of the thread's stack, its thread-local variables above it (on glibc 2.36, from any thread, the address
// the thread pointer less the descriptor's size gives). 0: not known (not inside the thread's stack).
extern "C" void* __libc_stack_end;
uintptr_t stack_top() {
    if (getpid() == pid_t(syscall(SYS_gettid))) return uintptr_t(__libc_stack_end);
    const auto descriptor = uintptr_t(pthread_self());
    pthread_attr_t attributes;
    void* bottom = nullptr;
    size_t size = 0;
    if (pthread_getattr_np(pthread_self(), &attributes) != 0) return 0;
    const bool known = pthread_attr_getstack(&attributes, &bottom, &size) == 0;
    pthread_attr_destroy(&attributes);
    if (!known || descriptor <= uintptr_t(bottom) || descriptor > uintptr_t(bottom) + size) return 0;
    return descriptor;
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

namespace {

#if defined(__aarch64__)
constexpr long not_shared = -1000000; // try_shared(): no fork made, `why` says why
// A fork sharing the parent's memory: the child's 0, the parent's pid or -errno; or not_shared, nothing done.
long try_shared(Plain& why) {
    constexpr uintptr_t most_kept = 1u << 20; // a deeper stack than this: a plain fork
    const uintptr_t top = stack_top(), here = uintptr_t(__builtin_frame_address(0));
    if (!top || here >= top) { why = Plain::NoStack; return not_shared; }
    if (top - here > most_kept) { why = Plain::Deep; return not_shared; }
    const uintptr_t room = top - here + 4096; // and this function's frame, below where it stands
    void* keep = std::malloc(room);
    if (!keep) { why = Plain::NoRoom; return not_shared; }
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
    if (pid == -ENOMEM) { why = Plain::Deep; return not_shared; } // the stack grew past what was kept for it
    errno = errno_was; // the child's writes to it were the parent's thread's
    if (pid > 0) shared_count.fetch_add(1, std::memory_order_relaxed);
    return pid;
}
#endif

// shared_fork() for `library` (null: QuickJS's os.exec(), nothing said): its first shared fork and its first plain one
// said, in the parent alone.
pid_t fork_for(Library* library) {
#if defined(__aarch64__)
    Plain why = Plain::Shared;
    const long pid = try_shared(why);
    if (pid == 0) return 0; // the child: nothing more on the parent's memory before its exec
    if (pid == not_shared) {
        if (library) note(*library, said_plain, why);
        return libc_fork();
    }
    if (pid < 0) {
        errno = int(-pid);
        return -1;
    }
    if (library) {
        const int errno_was = errno;
        note(*library, said_shared);
        errno = errno_was;
    }
    return pid_t(pid);
#else
    (void)library;
    return libc_fork();
#endif
}

} // namespace

namespace schwung {

void trust_forks(const void* inside, const std::string& file, const std::string& name) {
    Dl_info info {};
    if (!inside || !dladdr(inside, &info) || !info.dli_fbase) return;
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
    bool read = false;
    if (sized && content_of(file, content))
        for (const auto& r : candidates) read = read || (r.identity == content.identity && r.size == content.size);
    std::lock_guard<std::mutex> held(read_lock);
    Library* library = library_at(info.dli_fbase);
    if (!library) {
        const unsigned at = library_count.load(std::memory_order_relaxed);
        if (at >= libraries.size()) return; // more libraries than Melodee keeps: their forks plain, unsaid
        library = &libraries[at];
        std::snprintf(library->name.data(), library->name.size(), "%s", name.c_str());
        library->base.store(info.dli_fbase, std::memory_order_release);
        library_count.store(at + 1, std::memory_order_release);
        static std::once_flag started;
        std::call_once(started, [] { // what forks on audio threads did, said from here
            std::thread([] {
                for (;;) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    if (notes_due.load(std::memory_order_acquire)) say_due();
                }
            }).detach();
        });
    }
    if (read) library->shared.store(true, std::memory_order_release);
}

void forks_read(const std::string& file) {
    Read content {};
    if (!content_of(file, content)) return;
    std::lock_guard<std::mutex> held(read_lock);
    read_more.push_back(content);
}

pid_t shared_fork() { return fork_for(nullptr); }

unsigned shared_forks() { return shared_count.load(std::memory_order_relaxed); }

unsigned fork_notes_due() { return notes_due.load(std::memory_order_acquire); }

} // namespace schwung

extern "C" pid_t melodee_module_fork(void) {
    Dl_info info {};
    const void* caller = __builtin_extract_return_addr(__builtin_return_address(0));
    Library* library = dladdr(caller, &info) && info.dli_fbase ? library_at(info.dli_fbase) : nullptr;
    if (!library) return libc_fork(); // not a module's library: the C library's, unsaid
    if (library->shared.load(std::memory_order_acquire)) return fork_for(library);
    note(*library, said_plain, Plain::NotRead);
    return libc_fork();
}

extern "C" pid_t melodee_page_fork(void) { return schwung::shared_fork(); }

extern "C" int melodee_child_setuid(uid_t uid) { return int(syscall(SYS_setuid, uid)); }
extern "C" int melodee_child_setgid(gid_t gid) { return int(syscall(SYS_setgid, gid)); }
