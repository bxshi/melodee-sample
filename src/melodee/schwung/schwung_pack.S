/* SPDX-License-Identifier: AGPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 * Schwung's screen code and its licence (tools/schwung_pack.py) inside Melodee's
 * binary, read by src/melodee/schwung/mpc_device.cpp. Assembled from the
 * repository root, where build/schwung.pack is. */
    .section .rodata
    .balign 16
    .global melodee_schwung_code
    .global melodee_schwung_code_end
melodee_schwung_code:
    .incbin "build/schwung.pack"
melodee_schwung_code_end:
    .section .note.GNU-stack,"",%progbits
