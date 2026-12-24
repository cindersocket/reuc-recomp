"""Hash translation inputs before emitting the cache key; failures emit no key."""
import hashlib
import os
from pathlib import Path
import sys

try:
    texts = [Path(os.environ[name]).read_bytes() for name in ("GAME_DOL", "TRANSLATOR", "CFG", "HLECFG")]
    if os.environ.get("FASTCFG"):   # the fast translation (UC_FAST=1) reads one more file; the translator takes exactly four digests
        texts[3] += b"\0fast\0" + Path(os.environ["FASTCFG"]).read_bytes()
    digests = [hashlib.sha256(text).hexdigest() for text in texts]
except (OSError, KeyError) as error:
    sys.stderr.write("translation cache: %s\n" % error)
    sys.exit(1)
print("".join(digests))
