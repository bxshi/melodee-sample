// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Melodee entry point: the sample-base runtime (base/src/runtime/) hosting
// MelodeeApp, plus Melodee's own tools (--self-test, previews, sound check).
#include "runtime/app.h"
#include "runtime/control_socket.h"
#include "runtime/inventory.h"
#include "runtime/options.h"
#include "runtime/run_app.h"
#include "melodee/engine/stock_spring_ir.h"
#include "melodee/melodee_app.h"
#include "melodee/schwung/mpc_device.h"
#include "melodee/schwung/private_view.h"
#include "melodee/tools.h"
#include <sys/stat.h>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

int main(int argc, char** argv) {
    umask(0077);
    // Spring Reverb's spring, read from the stock app on this MPC (no Akai data ships with Melodee).
    if (!melodee::stock::load_spring_ir())
        std::cerr << "melodee: no stock app 1.4.0.8 at " << melodee::stock::stock_app_path
                  << ": Spring Reverb runs without its spring\n";
    try {
        if (auto code = melodee::run_tool(argc, argv)) return *code;
        auto options = parse_options(argc, argv, "melodee");
        switch (options.mode) {
        case Options::Mode::Run: {
            if (options.app != "melodee") throw std::runtime_error("This build runs only Melodee, not " + options.app);
            // Schwung's modules from the card (schwung/mpc_device.h), their folder and those beside it shown where
            // their code names them (/data/UserData, as a whole), in a mount namespace of Melodee's own made before its
            // first thread. Not shown, none is opened (their code would write to internal storage): each is listed
            // with why, a track naming one keeps it, the log says why. Only the MPC's build carries them; a product
            // that gave its own device (melodee-move) keeps it.
            if (schwung::use_mpc()) {
                std::string why;
                if (!schwung::show_at(schwung::view_folder(), schwung::view_at, why)) {
                    std::cerr << "melodee: Schwung's folders not shown to modules: " << why << '\n';
                    schwung::set_view_failure(why);
                }
            }
            auto app = std::make_unique<MelodeeApp>(); // Large: keep it off the stack.
            return run_app(*app, options);
        }
        case Options::Mode::Control: return send_control_command(options.runtime, options.command);
        case Options::Mode::ControlStream: return stream_control_commands(options.runtime);
        case Options::Mode::Hardware: return print_hardware();
        }
    } catch (const std::exception& error) {
        std::cerr << "melodee: " << error.what() << '\n';
    }
    return 1;
}
