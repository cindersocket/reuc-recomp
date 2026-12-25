#!/usr/bin/env python3
"""Downloads the open text and symbol fonts that the training pictures are drawn with: fetch_fonts.py work-folder"""
import concurrent.futures
import pathlib
import sys
import urllib.parse
import urllib.request

RAW = "https://raw.githubusercontent.com/"
GOOGLE = RAW + "google/fonts/main/"
SYMBOLS = {
    "NotoSansSymbols2.ttf": GOOGLE + "ofl/notosanssymbols2/NotoSansSymbols2-Regular.ttf",
    "NotoSansSymbols.ttf": GOOGLE + "ofl/notosanssymbols/NotoSansSymbols%5Bwght%5D.ttf",
    "NotoEmoji.ttf": GOOGLE + "ofl/notoemoji/NotoEmoji%5Bwght%5D.ttf",
    "LibreBarcode.ttf": GOOGLE + "ofl/librebarcode39/LibreBarcode39-Regular.ttf",
    "MaterialIcons.ttf": RAW + "google/material-design-icons/master/font/MaterialIcons-Regular.ttf",
    "MaterialIconsOutlined.otf": RAW + "google/material-design-icons/master/font/MaterialIconsOutlined-Regular.otf",
    "fa-solid.ttf": RAW + "FortAwesome/Font-Awesome/6.x/webfonts/fa-solid-900.ttf",
    "Phosphor-Fill.ttf": RAW + "phosphor-icons/web/master/src/fill/Phosphor-Fill.ttf",
    "Phosphor-Bold.ttf": RAW + "phosphor-icons/web/master/src/bold/Phosphor-Bold.ttf",
}

work = pathlib.Path(sys.argv[1])
wanted = {work / "icons" / name: url for name, url in SYMBOLS.items()}
for line in (pathlib.Path(__file__).parent / "fonts.txt").read_text().split("\n"):
    if line:
        wanted[work / "fonts" / line.rsplit("/", 1)[1]] = GOOGLE + urllib.parse.quote(line)


def fetch(item):
    path, url = item
    if path.exists():
        return None
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        path.write_bytes(urllib.request.urlopen(url, timeout=60).read())
    except OSError as error:
        return f"{url}: {error}"


with concurrent.futures.ThreadPoolExecutor(8) as pool:
    failed = [line for line in pool.map(fetch, wanted.items()) if line]
print(len(wanted), "fonts,", len(failed), "failed", *failed, sep="\n" if failed else " ")
