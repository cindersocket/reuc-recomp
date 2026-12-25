#!/usr/bin/env python3
"""Writes the trained network as assets/art_upscaler.bin: export.py model.pt out.bin (8-bit weights, one scale per output channel)."""
import struct
import sys

import numpy as np
import torch

channels, blocks, state = torch.load(sys.argv[1], map_location="cpu")
names = ["head"] + [f"body.{i}.{c}" for i in range(blocks) for c in "ab"] + ["join", "tail"]
with open(sys.argv[2], "wb") as out:
    out.write(struct.pack("<4sII", b"UUP1", channels, blocks))
    for name in names:
        weight, bias = state[name + ".weight"].numpy(), state[name + ".bias"].numpy()
        scale = np.maximum(np.abs(weight).max((1, 2, 3)), 1e-9) / 127
        out.write(scale.astype("<f4").tobytes() + bias.astype("<f4").tobytes())
        out.write(np.rint(weight / scale[:, None, None, None]).astype(np.int8).tobytes())
