#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
# Build Melodee for the MPC Sample (linux/arm64) in its build image (the base's
# plus tools/plugin_support/Dockerfile),
# and the stem separator, the note program and the iPhone's programs beside it (make stems, tools/stems/build.py; make
# notes, tools/notes/build.py; make iphone, tools/iphone/build.py),
# then run the tests, the sound self-test, the monkey test (random hands on every
# control, src/melodee/monkey.cpp) and the page previews, the MPC's and Ableton Move's (build/melodee-move-preview).
set -eu
cd "$(dirname "$0")"
[ -f base/base.mk ] && [ -f core/core.mk ] || git submodule update --init
python3 tools/dependencies.py
# The version the Credits page shows: ./release.sh names it, else git describe.
MELODEE_VERSION=$(printf %s "${MELODEE_VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo dev)}" | tr -cd 'A-Za-z0-9._+-')
export MELODEE_VERSION
docker build --platform linux/arm64 -t sample-base-builder base/tools
# Melodee's own image on top: the plug-in support pack's cross compiler and GUI libraries.
docker build --platform linux/arm64 -t melodee-builder tools/plugin_support
docker run --rm --platform linux/arm64 -v "$PWD:/work" -e MELODEE_VERSION melodee-builder \
    sh -c 'make -j4 && make stems && make notes && make iphone && python3 -m unittest discover -s tests -v && python3 -m unittest discover -s core/tests -v && build/melodee --self-test build/test.wav && build/melodee --melodee-monkey && build/melodee --melodee-move-jobs && build/melodee --melodee-record-notes && mkdir -p build/melodee-preview && build/melodee --melodee-preview build/melodee-preview && build/melodee --melodee-move-preview build/melodee-move-preview'
