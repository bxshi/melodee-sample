// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <sys/types.h>
#include <cstdint>
#include <string>

// A module that starts a program forks Melodee to do it (Webstream's yt-dlp and its searches, Radio Garden's ffmpeg,
// Radio Garden's page through QuickJS's os.exec()). A plain fork() copies the page tables of the whole app, hundreds of
// megabytes, while it holds the memory's lock, and every page the audio thread then writes faults once to be copied:
// a block or two came late on the MPC for each search. The child then only execs.
//
// Melodee's own build links fork() to melodee_module_fork() (Makefile: --defsym, exported, so a module's library finds
// it before the C library's). A library whose code between fork() and its exec was read and found to do nothing but
// what such a child may do on memory it shares with its parent (module_fork.cpp: the list, by the file's content) gets
// shared_fork(): the child runs on the parent's memory, the parent's thread waits until it has exec'd or ended (as
// posix_spawn() does), and the parent's stack, which the child ran on, is put back as it was. Everything else (a
// module never read, a new build of one, a child that never execs, Melodee's own code) gets the C library's fork(),
// as before.
namespace schwung {

// A module's library opened (module_host.cpp, any thread but the audio thread's): `inside` an address in it, `file`
// what was opened, `name` its module's (as said on stderr). Its forks are shared from now on if its content is one of
// those read. Once a library, on stderr: its first shared fork, and its first fork that was the C library's, with why
// (its library not read; its thread's stack not known, or too deep to keep). Never from a thread that plays modules
// (plays_modules()): what a fork there did is said a moment later from a thread of this file's own; never in a child.
// Each library opened is kept a record of, read or not, for as long as Melodee runs (a library is never closed); one
// that forks with no record (not a module's own, or one whose record could not be made) is said by its file.
void trust_forks(const void* inside, const std::string& file, const std::string& name);
// The tests': `file`'s content counts as read.
void forks_read(const std::string& file);

// fork() with the parent's memory shared until the child execs or ends; the C library's where it cannot (not on
// aarch64, a stack too deep to keep). Not on the audio thread (it allocates); the calling thread waits for the child's
// exec.
pid_t shared_fork();
// How many forks shared_fork() made shared since Melodee started.
unsigned shared_forks();
// Notes of forks made on threads that play modules, not said yet (the tests').
unsigned fork_notes_due();

} // namespace schwung

extern "C" {
// What Melodee's fork() is (Makefile): shared_fork() for a library trust_forks() found read, else the C library's.
pid_t melodee_module_fork(void);
// QuickJS's os.exec() (build/deps/quickjs/quickjs-libc.c, built with fork, setuid and setgid named so): its child
// moves and closes descriptors, may change folder and user, and execs or _exit()s, so always shared_fork().
pid_t melodee_page_fork(void);
// Its child's setuid() / setgid(): the kernel's alone, for the one thread the child is (the C library's would ask
// every thread of the parent's, whose memory it shares).
int melodee_child_setuid(uid_t uid);
int melodee_child_setgid(gid_t gid);
}
