#!/usr/bin/env python3
"""Prepares sharper versions of the game's movies from the player's own disc files, once, on a computer with a graphics chip.

    python sharpen.py <folder with Data/movie/*.sfd, or some .sfd files> --out <game folder>/data/movies [--model realesr-general-x4v3.pth]

Every picture goes through Real-ESRGAN (general x4v3) and is kept at 1280x960 as AV1. The game shows them in place of its own pictures and keeps its own
timing, sound and subtitles. The intro is left out of a folder: it gains nothing. Stopping is safe at any time: finished movies are skipped at the next run. Needs ffmpeg with libsvtav1 on PATH, and
`pip install torch numpy spandrel`. The result is made from the game's movies: it is for the owner of the disc, not for sharing.
"""
import argparse
import hashlib
import pathlib
import queue
import subprocess
import sys
import threading
import time
import urllib.request

import numpy as np
import torch
import torch.nn.functional as F
from spandrel import ModelLoader

MODEL_URL = "https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesr-general-x4v3.pth"
MODEL_SHA256 = "8dc7edb9ac80ccdc30c3a5dca6616509367f05fbc184ad95b731f05bece96292"
WIDTH, HEIGHT = 640, 480
LEFT_OUT = {"MV_000_0"}   # the intro: a drawn screen-line effect that gains nothing from sharpening


def load_model(path, device):
    path = pathlib.Path(path)
    if not path.exists():
        print("downloading", MODEL_URL)
        path.write_bytes(urllib.request.urlopen(MODEL_URL, timeout=60).read())
    if hashlib.sha256(path.read_bytes()).hexdigest() != MODEL_SHA256:
        sys.exit(f"{path} is not the expected model")
    model = ModelLoader().load_from_file(path).model.eval().to(device)
    return model if device == "cpu" else model.half()


def packets(path):
    text = subprocess.run(["ffprobe", "-v", "error", "-count_packets", "-select_streams", "v:0", "-show_entries", "stream=nb_read_packets", "-of", "csv=p=0", path],
                          capture_output=True, text=True, check=True).stdout
    return int(text.strip().strip(",").split(",")[0])


def target(movie, out):
    """The size in the name ties the pictures to this very file: a mod's movie of the same name keeps its own."""
    return out / f"{movie.stem}-{movie.stat().st_size}.ivf"


def sharpen(movie, out, model, device, limit, report):
    done = target(movie, out)
    part = done.with_suffix(".part")
    colours = "scale={}_color_matrix=bt601:{}_range=pc"   # the game uses the whole range of its movies, whatever the file says
    reader = subprocess.Popen(["ffmpeg", "-v", "error", "-i", movie, "-map", "0:v:0", "-fps_mode", "passthrough", "-vf", colours.format("in", "in"),
                               "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
    writer = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{WIDTH * 2}x{HEIGHT * 2}", "-r", "30000/1001", "-i", "-",
                               "-vf", colours.format("out", "out"), "-pix_fmt", "yuv420p", "-colorspace", "smpte170m", "-color_range", "pc",
                               "-c:v", "libsvtav1", "-preset", "7", "-crf", "30", "-maxrate", "8M", "-bufsize", "16M", "-g", "150", "-f", "ivf", part], stdin=subprocess.PIPE, stderr=subprocess.PIPE)
    errors = []
    threading.Thread(target=lambda: errors.extend(line for line in writer.stderr if not line.startswith(b"Svt")), daemon=True).start()
    pictures = queue.Queue(8)

    def write():
        while (picture := pictures.get()) is not None:
            try:
                writer.stdin.write(picture)
            except BrokenPipeError:
                pass   # reported below by the exit code
    thread = threading.Thread(target=write)
    thread.start()
    count = 0
    try:
        while count != limit:
            data = reader.stdout.read(WIDTH * HEIGHT * 3)
            if len(data) < WIDTH * HEIGHT * 3:
                break
            picture = torch.from_numpy(np.frombuffer(data, np.uint8).reshape(HEIGHT, WIDTH, 3).copy()).to(device).permute(2, 0, 1)[None]
            picture = (picture.float() if device == "cpu" else picture.half()) / 255
            with torch.inference_mode():
                large = F.avg_pool2d(model(picture), 2).clamp(0, 1)[0].permute(1, 2, 0)
            pictures.put(large.float().mul(255).round().byte().cpu().numpy().tobytes())
            count += 1
            report(count)
    finally:
        reader.kill()
        pictures.put(None)
        thread.join()
        writer.stdin.close()
        failed = writer.wait()
    if failed:
        sys.exit(f"{movie.name}: ffmpeg failed: {b''.join(errors).decode(errors='replace')}")
    return part, done, count


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("movies", nargs="+", type=pathlib.Path)
    parser.add_argument("--out", required=True, type=pathlib.Path)
    parser.add_argument("--model", default=pathlib.Path(__file__).with_name("realesr-general-x4v3.pth"))
    parser.add_argument("--limit", type=int, default=-1, help="only the first pictures of each movie (a trial)")
    args = parser.parse_args()
    movies = sorted(movie for path in args.movies for movie in ([m for m in path.rglob("Data/movie/*.sfd") if m.stem not in LEFT_OUT] if path.is_dir() else [path]))
    args.out.mkdir(parents=True, exist_ok=True)
    todo = [(movie, packets(movie)) for movie in movies if not target(movie, args.out).exists()]
    total = sum(count for _, count in todo)
    print(len(movies), "movies,", len(todo), "to do,", total, "pictures", flush=True)
    if not todo:
        return
    device = "mps" if torch.backends.mps.is_available() else "cuda" if torch.cuda.is_available() else "cpu"
    model = load_model(args.model, device)
    started, before, last = time.time(), 0, [0.0]
    for movie, pictures in todo:
        def report(count):
            now = time.time()
            if now - last[0] < 10:
                return
            last[0] = now
            speed = (before + count) / (now - started)
            print(f"{movie.name} {count}/{pictures}, {speed:.1f} a second, {(total - before - count) / speed / 60:.0f} minutes left in all", flush=True)
        part, done, count = sharpen(movie, args.out, model, device, args.limit, report)
        if args.limit < 0 and count != pictures:
            sys.exit(f"{movie.name}: {count} of {pictures} pictures could be read")
        part.rename(done)
        before += count
        print(f"{done.name}: {count} pictures, {done.stat().st_size / 1e6:.1f} MB", flush=True)


if __name__ == "__main__":
    main()
