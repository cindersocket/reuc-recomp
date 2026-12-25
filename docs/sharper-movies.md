# Sharper movies

The game's movies are 640x480. You can prepare sharper versions of them once, on a computer with a graphics chip, and the game then shows those in place of its own pictures. Sound, timing and subtitles stay the game's. Without prepared movies nothing changes.

## Preparing them

You need Python 3, [ffmpeg](https://ffmpeg.org) with `libsvtav1` on `PATH`, and about 1 GB of free space.

```
pip install torch numpy spandrel
python tools/movie_sharpen/sharpen.py game/DATA --out data/movies
```

`game/DATA` is the unpacked disc, `data/movies` the folder beside the game's program. The first run downloads the network (Real-ESRGAN general x4v3, BSD-3-Clause, 5 MB). All movies take several hours: about 95,000 pictures at 5 to 10 a second on an Apple M4 Max. You can stop at any time; the next run skips the finished movies. The intro (`MV_000_0`) is left out: it is a drawn screen-line effect that gains nothing. Give the `.sfd` file itself to prepare it anyway.

The result is made from the game's own movies. It is for you, not for sharing.

## Good to know

- Each file is named after the movie and the size of its `.sfd`, so a mod that replaces a movie keeps its own pictures.
- When a picture is missing, damaged or not ready in time, the game shows its own.
- The log says `[movie] ... sharper pictures from number 0` when a prepared movie plays.
- Deleting `data/movies` brings the original pictures back.
- Demos and deterministic test runs always use the game's own pictures.
