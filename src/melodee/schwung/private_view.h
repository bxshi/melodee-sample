// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <string>

// Schwung's folder as Melodee alone sees it (mpc_device.h): modules name /data/UserData/schwung in their code, and on
// the MPC that folder is internal storage, another app's or not there at all. In a mount namespace of Melodee's own a
// folder in RAM (the view) is seen there instead. Nothing under it on the disk is written, moved or made: what another
// app left there stays as it was, unseen here. The rest is the device's as before: what Melodee and the programs it
// starts write anywhere else on /data reaches the disk, and a card mounted or unmounted (lent to a computer through
// edisksd) on either side is so on the other, as the mounts that hold / and /media stay shared.
namespace schwung {

// Main thread, before the first thread starts (a namespace is the calling thread's). `view` is what the process sees
// at `place` from then on. Its mount alone is made private (/data on the MPC), so what is mounted there now reaches no
// other program. Where `place` is not there, a tmpfs takes the place of the folder above it that is (/data/UserData),
// each of its entries bound back in from below, and `place` made in it; it is read only after, so nothing written
// there is lost in RAM unseen. False with `why`, nothing changed and the process still in the namespace it started
// in: the mounts are not shared (a card lent would stay mounted on one side), `place` is not on a mount of its own,
// other threads run, the namespace is refused, or a step after it fails.
bool show_at(const std::string& view, const std::string& place, std::string& why);

} // namespace schwung
