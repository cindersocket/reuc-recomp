# The upscaler for logos and letters

At the first start the game enlarges its own low-resolution lettering (the start-up logos, the title and the two text fonts) four times and keeps the
result in `data/lettering`. This folder holds what made the small network that does it, `assets/art_upscaler.bin`. Neither the network's file nor this
folder holds a picture of the game: the enlarging happens on the player's machine, from the player's files. The code that runs the network is
`game/art_upscaler.cpp`; the CMake option `UC_SHARP_ART=OFF` leaves all of it out.

## The network

EDSR (Lim et al., 2017) in a small size, 48 channels and 8 blocks, 383,000 weights of 8 bits each, on top of a bilinear enlargement. Input and output are
RGBA with the colour multiplied by alpha.

## What it learned from

Pictures drawn by `pictures.py` and `shapes.py`: made-up words, symbols, outlines, stripes and shapes, drawn large, then damaged by `damage.py` as an
export to a small game texture does. The network learns the way back. The text fonts are the open ones in `fonts.txt` (Google Fonts, SIL OFL 1.1 or
Apache 2.0). The symbols come from Noto (OFL), Material Icons (Apache 2.0), Font Awesome Free (OFL) and Phosphor (MIT). No font is part of the game or of
this repository. The shipped weights also saw the Noto and STIX fonts that come with macOS.

Four of the game's logos, redrawn by hand, measured the network and chose which state of it was kept. They were never trained on, and they are not here:
they show other companies' marks. On them the network leaves 0.68 of the error of plain enlarging.

## Doing it again

```
python -m venv v && v/bin/pip install torch numpy pillow fonttools
mkdir work && v/bin/python fetch_fonts.py work && cd work
../v/bin/python ../pictures.py 1200                                        # 5 GB in hi.npy
../v/bin/python ../train.py 2700 stage1.pt                                 # seconds; Apple M-series or CUDA
../v/bin/python ../train.py 2400 long.pt --start stage1.pt
../v/bin/python ../export.py long.pt ../../../assets/art_upscaler.bin
```

A new network has a new number, so every installation enlarges its pictures again at the next start. `test_art_upscaler` checks the code around the
network, not its looks: look at the logos.
