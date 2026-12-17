// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/net/child.h"
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#include <algorithm>
#include <cerrno>
#include <memory>

namespace melodee::net {
namespace {
// What a child is started with, every byte made before it is: until it runs its program it shares Melodee's memory
// (CLONE_VM | CLONE_VFORK, as posix_spawn does, so no page of the audio thread's is copied) and may only make system
// calls.
struct Launch {
    std::vector<std::string> words;
    std::vector<char*> argv, envp;
    int in = -1, out = -1, err = -1;
    pid_t melodee = 0;
    int last_fd = 0;
    bool outlives = false; // the guard (UsbLease::relink()): no PR_SET_PDEATHSIG, a session of its own
    volatile int failed = 0;
};

int launched(void* given) {
    auto& l = *static_cast<Launch*>(given);
    // No handler of Melodee's may run here, and the program starts with none of them; signals were blocked by the
    // parent before the clone, and stay so until the exec.
    struct sigaction plain {};
    plain.sa_handler = SIG_DFL;
    for (int n = 1; n < NSIG; ++n) ::sigaction(n, &plain, nullptr);
    // It ends with Melodee, a kill too (the parent is the lease's thread, which outlives it); one started as Melodee
    // went is ended here. The guard alone outlives it, in a session of its own, so nothing sent to Melodee's process
    // group reaches it.
    if (l.outlives) {
        if (::setsid() < 0) {
            l.failed = errno;
            ::_exit(127);
        }
    }
#if defined(__linux__)
    else if (::prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || ::getppid() != l.melodee) {
        l.failed = ESRCH;
        ::_exit(127);
    }
    sched_param normal {};
    ::sched_setscheduler(0, SCHED_OTHER, &normal);
#endif
    const rlimit no_core {0, 0}; // what it holds in memory never goes to a file
    ::setrlimit(RLIMIT_CORE, &no_core);
    if (::dup2(l.in, 0) < 0 || ::dup2(l.out, 1) < 0 || ::dup2(l.err, 2) < 0) {
        l.failed = errno;
        ::_exit(127);
    }
    // None of Melodee's files stays open in it (a card's file would keep the card from being lent).
#if defined(__linux__)
    if (::syscall(SYS_close_range, 3u, ~0u, 0u) != 0)
#endif
        for (int fd = 3; fd < l.last_fd; ++fd) ::close(fd);
    sigset_t none;
    sigemptyset(&none);
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    ::execve(l.argv[0], l.argv.data(), l.envp.data());
    l.failed = errno ? errno : ENOEXEC;
    ::_exit(127);
}
} // namespace

pid_t launch(const std::vector<std::string>& words, int out, bool outlives, bool quiet, const std::vector<std::string>& environment) {
    Launch l;
    l.words = words;
    l.outlives = outlives;
    for (auto& word : l.words) l.argv.push_back(word.data());
    l.argv.push_back(nullptr);
    static char path[] = "PATH=/usr/sbin:/usr/bin:/sbin:/bin"; // the scripts' mv, sleep, rm and rmdir
    std::vector<std::string> given = environment;
    l.envp = {path};
    for (auto& one : given) l.envp.push_back(one.data());
    l.envp.push_back(nullptr);
    l.in = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    const int nothing = out < 0 || quiet ? ::open("/dev/null", O_WRONLY | O_CLOEXEC) : -1;
    l.out = out < 0 ? nothing : out;
    l.err = quiet ? nothing : l.out;
    rlimit files {};
    ::getrlimit(RLIMIT_NOFILE, &files);
    l.last_fd = int(std::min<rlim_t>(files.rlim_cur, 65536));
    l.melodee = ::getpid();
    pid_t pid = -1;
    if (l.in >= 0 && l.out >= 0 && l.err >= 0) {
        sigset_t all, before;
        sigfillset(&all);
        ::pthread_sigmask(SIG_SETMASK, &all, &before);
#if defined(__linux__)
        std::unique_ptr<char[]> stack(new char[64 << 10]);
        pid = ::clone(launched, stack.get() + (64 << 10), CLONE_VM | CLONE_VFORK | SIGCHLD, &l);
#else
        pid = ::fork(); // the Mac's tests
        if (!pid) launched(&l);
#endif
        const int error = errno;
        ::pthread_sigmask(SIG_SETMASK, &before, nullptr);
        errno = error;
        if (pid > 0 && l.failed) {
            ::waitpid(pid, nullptr, 0);
            errno = l.failed;
            pid = -1;
        }
    }
    if (l.in >= 0) ::close(l.in);
    if (nothing >= 0) ::close(nothing);
    return pid;
}

int finish(pid_t pid, unsigned ms) {
    int status = 0;
    for (unsigned waited = 0;; waited += 10) {
        const pid_t got = ::waitpid(pid, &status, WNOHANG);
        if (got == pid) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (got < 0) return -1;
        if (waited >= ms) break;
        ::usleep(10000);
    }
    ::kill(pid, SIGKILL);
    ::waitpid(pid, &status, 0);
    return -1;
}

bool closing_pipe(int ends[2]) {
#if defined(__linux__)
    return ::pipe2(ends, O_CLOEXEC | O_NONBLOCK) == 0;
#else
    if (::pipe(ends) != 0) return false;
    for (int n = 0; n < 2; ++n) {
        ::fcntl(ends[n], F_SETFD, FD_CLOEXEC);
        ::fcntl(ends[n], F_SETFL, O_NONBLOCK);
    }
    return true;
#endif
}

} // namespace melodee::net
