// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once

// Internal storage kept out of reach of Schwung's modules on the MPC. Their code is rewritten to the view in RAM
// (mpc_device.h user_data_alias()); what still names /data/UserData (a path a module puts together as it runs) is
// refused here. Melodee's build defines the C library's calls that open, make, remove, rename or link a file or folder,
// exported (Makefile), so a module's library finds them before the C library's: each one given a path under
// /data/UserData fails with EACCES and is said on stderr with the library it came from (64 lines at the most); every
// other path goes to the C library's own. Programs a module starts (exec) are not reached: their scripts are rewritten
// as they are copied. Relative paths are not looked at (Melodee and modules never work from a folder under it).
namespace schwung {

// Off as Melodee starts (every call the C library's); use_mpc() turns it on. Any thread.
void guard_user_data(bool on);
// Whether `path` names /data/UserData or a path under it (repeated slashes and "." parts read as the kernel reads them).
bool in_user_data(const char* path);
// Calls refused since Melodee started.
unsigned user_data_refusals();

} // namespace schwung
