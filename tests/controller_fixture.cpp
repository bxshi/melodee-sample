// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_abi.h"
#include <cstring>

namespace {

struct FixtureState {
    MelodeeControllerHostV1 host {};
    int state_updates = 0;
    int last_track = -1;
};

void* fixture_create(const MelodeeControllerHostV1* host) {
#ifdef NULL_CREATE_FIXTURE
    if (host && host->send_midi) {
        const uint8_t leaky[] = {0xf0, 0x7d, 0x55, 0xf7};
        host->send_midi(host->ctx, "daw", leaky, sizeof(leaky));
    }
    if (host && host->shift) {
        host->shift(host->ctx, 1);
    }
    return nullptr;
#else
    auto* st = new FixtureState();
    st->host = *host;
    return st;
#endif
}

void fixture_destroy(void* inst) {
    delete static_cast<FixtureState*>(inst);
}

#ifndef BAD_ABI_FIXTURE
void fixture_on_connect(void* inst) {
    auto* st = static_cast<FixtureState*>(inst);
    const uint8_t hello[] = {0xf0, 0x7d, 0x01, 0xf7};
    st->host.send_midi(st->host.ctx, "daw", hello, sizeof(hello));
}

void fixture_on_disconnect(void* inst) {
    auto* st = static_cast<FixtureState*>(inst);
    const uint8_t bye[] = {0xf0, 0x7d, 0x00, 0xf7};
    st->host.send_midi(st->host.ctx, "daw", bye, sizeof(bye));
}

void fixture_on_midi(void* inst, const char* role, const uint8_t* bytes, uint32_t size) {
    auto* st = static_cast<FixtureState*>(inst);
    if (!role || !bytes || size < 3) return;
    // CC 20 on daw: turn K4 (index 3) and echo an ACK SysEx.
    if (std::strcmp(role, "daw") == 0 && (bytes[0] & 0xf0u) == 0xb0u && bytes[1] == 20) {
        const int delta = (bytes[2] < 64) ? int(bytes[2]) : (int(bytes[2]) - 128);
        st->host.knob_turn(st->host.ctx, 3, delta, 0, "default");
        const uint8_t ack[] = {0xf0, 0x7d, 0x02, bytes[2], 0xf7};
        st->host.send_midi(st->host.ctx, "daw", ack, sizeof(ack));
    }
    // Note 60 on daw: hold Shift (to verify native disconnect cleanup).
    if (std::strcmp(role, "daw") == 0 && (bytes[0] & 0xf0u) == 0x90u && bytes[1] == 60) {
        st->host.shift(st->host.ctx, bytes[2] > 0 ? 1 : 0);
    }
}

void fixture_on_state(void* inst, const MelodeeControllerStateV1* state) {
    auto* st = static_cast<FixtureState*>(inst);
    if (!state) return;
    ++st->state_updates;
    if (state->track_index != st->last_track) {
        st->last_track = state->track_index;
        const uint8_t led[] = {0xb0, 0x50, uint8_t(state->track_index & 0x7f)};
        st->host.send_midi(st->host.ctx, "daw", led, sizeof(led));
    }
}

const MelodeeControllerDriverV1 kGoodDriver = {
    MELODEE_CONTROLLER_ABI_VERSION,
    "test-fixture",
    fixture_create,
    fixture_destroy,
    fixture_on_connect,
    fixture_on_disconnect,
    fixture_on_midi,
    fixture_on_state,
    nullptr,
};
#else
const MelodeeControllerDriverV1 kBadDriver = {
    999u,
    "bad-abi-fixture",
    fixture_create,
    fixture_destroy,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};
#endif

} // namespace

extern "C" const MelodeeControllerDriverV1* melodee_controller_driver_v1(void) {
#ifdef BAD_ABI_FIXTURE
    return &kBadDriver;
#else
    return &kGoodDriver;
#endif
}
