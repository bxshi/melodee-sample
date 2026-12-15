#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""A note network as the note program reads it (tools/notes/notes_engine.cpp): the part that finds where notes
begin, for sections of 501 frames, its numbers in 8 bits.

    uv run --no-project --python 3.11 --with torch,librosa,torchlibrosa,matplotlib,mido,onnx,onnxruntime,onnxscript \\
        python3 tools/notes/convert_model.py guitar-fl.pth piano_transcription_inference RECORDINGS guitar.onnx

Run by hand: it needs PyTorch, which the build image has not. The release uses the two files it made
(src/melodee/dependencies.py has their SHA-256): guitar.onnx, and piano.onnx from piano.pth of the same place.

  guitar-fl.pth                  https://huggingface.co/xavriley/midi-transcription-models (MIT)
  piano_transcription_inference  a checkout of https://github.com/xavriley/piano_transcription_inference, commit
                                 7568dc7f78b625e40cf9776e2806d164006610e3 (MIT)
  RECORDINGS                     a folder of guitar recordings as WAV, 8 s or longer. The 8-bit steps are set to the
                                 levels they cause in the network; nothing of them is in the file. The release's were 12
                                 of GuitarSet's: players 00 to 02, BN1-129-Eb_comp, Funk1-97-C_solo, Jazz2-187-F#_comp
                                 and Rock3-117-Bb_solo; piano.onnx's were 30 s,
                                 from 10 s in, of four of the Saarland Music Data's piano pieces: Bach's BWV 849,
                                 871, 875 and 888, the first movement of each

On GuitarSet's players 03 to 05 (180 recordings) its starts score F 0.89 for chords and 0.92 for single lines, the whole
network in 32 bits 0.90 and 0.92.
"""
from pathlib import Path
import sys
import tempfile

import librosa
import numpy as np
from numpy._core import multiarray
from onnxruntime.quantization import CalibrationDataReader, CalibrationMethod, QuantFormat, QuantType, quantize_static
from onnxruntime.quantization.shape_inference import quant_pre_process
import torch

FRAMES, FIRST = 501, 200  # a section's, and the frame of each recording it begins at


def network(checkpoint, code):
    sys.path.insert(0, str(code))
    from piano_transcription_inference.models import Regress_onset_offset_frame_velocity_CRNN
    model = Regress_onset_offset_frame_velocity_CRNN(frames_per_second=100, classes_num=88)
    # The file has numpy values in it: those types alone are let in, and nothing in it is run.
    torch.serialization.add_safe_globals([(multiarray._reconstruct, "numpy.core.multiarray._reconstruct"), (multiarray.scalar, "numpy.core.multiarray.scalar"),
                                          np.ndarray, np.dtype] + [type(np.dtype(t)) for t in ("f4", "f8", "i4", "i8", "u4", "u8", "bool")])
    model.load_state_dict(torch.load(checkpoint, map_location="cpu", weights_only=True)["model"], strict=False)
    return model.eval()


class Starts(torch.nn.Module):
    """From the spectrum to how likely each key begins at each frame."""

    def __init__(self, model):
        super().__init__()
        self.model = model

    def forward(self, mel):
        m = self.model
        x = m.bn0(mel.transpose(1, 3)).transpose(1, 3)
        onset, velocity = m.reg_onset_model(x), m.velocity_model(x)
        y, _ = m.reg_onset_gru(torch.cat((onset, onset ** 0.5 * velocity), 2))
        return torch.sigmoid(m.reg_onset_fc(y))


def sections(model, recordings):
    for path in sorted(Path(recordings).glob("*.wav")):
        sound = librosa.load(path, sr=16000)[0][:160000]
        with torch.no_grad():
            mel = model.logmel_extractor(model.spectrogram_extractor(torch.tensor(sound[None], dtype=torch.float32))).numpy()
        if mel.shape[2] >= FIRST + FRAMES:
            yield mel[:, :, FIRST:FIRST + FRAMES]


class Reader(CalibrationDataReader):
    def __init__(self, parts):
        self.parts = iter(parts)

    def get_next(self):
        part = next(self.parts, None)
        return None if part is None else {"mel": part}


def main():
    checkpoint, code, recordings, out = (Path(word) for word in sys.argv[1:5])
    model = network(checkpoint, code)
    parts = list(sections(model, recordings))
    if not parts:
        raise SystemExit(f"no recordings of 8 s in {recordings}")
    with tempfile.TemporaryDirectory() as temp:
        whole, ready = f"{temp}/whole.onnx", f"{temp}/ready.onnx"
        torch.onnx.export(Starts(model).eval(), (torch.tensor(parts[0]),), whole, input_names=["mel"], output_names=["starts"], opset_version=17, dynamo=False)
        quant_pre_process(whole, ready, skip_symbolic_shape=True)
        quantize_static(ready, str(out), Reader(parts), quant_format=QuantFormat.QDQ, per_channel=True, activation_type=QuantType.QUInt8,
                        weight_type=QuantType.QInt8, op_types_to_quantize=["Conv", "MatMul", "Gemm"], calibrate_method=CalibrationMethod.MinMax)
    print(f"{out}: {out.stat().st_size} bytes, from {len(parts)} recordings")


if __name__ == "__main__":
    main()
