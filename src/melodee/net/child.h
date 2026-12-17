// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <string>
#include <sys/types.h>
#include <vector>

// The programs Melodee's network code runs beside it: udhcpc and ip (net/usb_lease.h), the iPhone's (net/iphone_tether.h).
// Started from a thread that outlives them, at normal priority on the cores that thread is kept on. Not for the audio or
// MIDI threads.
namespace melodee::net {

// `words` (the program's path first) started with nothing of Melodee's but its output, `out` (/dev/null where -1), its
// errors there too unless `quiet` (/dev/null then); -1 with errno where it did not start. It is ended with Melodee, a
// crash too, unless it `outlives` it. `environment` ("NAME=value") is added to a PATH, all it has otherwise. It leaves no
// core file.
pid_t launch(const std::vector<std::string>& words, int out, bool outlives = false, bool quiet = false,
             const std::vector<std::string>& environment = {});

// The exit status of `pid` once it has ended, waited for `ms` at the most (then killed): -1 where it was.
int finish(pid_t pid, unsigned ms);

// A pipe that no program started meanwhile holds, neither end waiting.
bool closing_pipe(int ends[2]);

} // namespace melodee::net
