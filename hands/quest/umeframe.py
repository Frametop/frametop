"""UmeFrame's decoders for Meta's model files, fetched at a pinned commit and checked by sha256.

build.py reads the Quest 3's hand model with UmeFrame's tools (github.com/Minty245/UmeFrame,
docs/meta_runtime/tools, MIT). They aren't part of Frametop: extract.py fetches these files into a
private temporary folder for one build and deletes them after it (user, 2026-12-07: fetch them pinned at
run time rather than keep them in the repo). Only the numpy-only parts are fetched; the PyTorch export
isn't needed (build.py writes the ONNX files).

  fetch(dest, opener=urllib.request.urlopen)   ->  dest, with every file in FILES, each checked
"""
import hashlib
import os
import urllib.request

REPO = "Minty245/UmeFrame"
COMMIT = "20489d97723d3d6640b818a7b818bf8f2045a11b"
TOOLS = "docs/meta_runtime/tools"
URL = f"https://raw.githubusercontent.com/{REPO}/{COMMIT}/{TOOLS}/"
USER_AGENT = "frametop-quest-extract"
TIMEOUT = 30   # s, per file
MAX_SIZE = 1 << 20   # each file is a few kB; anything bigger isn't one of them
FILES = {
    "boltnn_decode.py": "df55504bf8f6ca977f4b1f7f3ac58565ef6d2841e0c79affefb9c923b6cf6d3a",
    "boltnn_encoder.py": "4d201bdd546d2ba5b54ca2c2a5ea306100640e73416517b8ebaf1b2bdc46923f",
    "boltnn_extract_ctx.py": "ad307694dbe3a17d9f5e11e327e43659b8a9a955c9a0606250553658d5b6ccca",
    "dpe_v32/dpe_v32.py": "ddd8d64f335cd5af9a2af3b03ebfc22564b081cb1fc24d8196ef929603ff3b84",
    "ftl_reference.py": "7597ab154998637d9af0c87d4c4416cbaee1efbb62885779be50fe090e8f15d6",
    "meta_hand_model.py": "937e11c2b4a1866792b5a23e206bf4eccfe9b0e2dc8b90dd2a58667469413348",
    "pte_read.py": "06585164e647b9be03e5a7b15258adce04e8e8a0c2898f6960f9b4862fcda55d",
    "ptez_unpack.py": "f29e7daadbda13605bf30977f7ea492a73574ec3739ea0f2b6358ffc8009c6c9",
}


class FetchError(Exception):
    pass


def fetch(dest, opener=urllib.request.urlopen):
    """Download FILES into dest (made 0700) and check each one; raises FetchError on any problem."""
    os.makedirs(dest, mode=0o700, exist_ok=True)
    for name, want in FILES.items():
        req = urllib.request.Request(URL + name, headers={"User-Agent": USER_AGENT})
        try:
            with opener(req, timeout=TIMEOUT) as r:
                data = r.read(MAX_SIZE + 1)
        except OSError as e:
            raise FetchError(f"couldn't download UmeFrame's {name}: {e}") from e
        got = hashlib.sha256(data).hexdigest()
        if len(data) > MAX_SIZE or got != want:
            raise FetchError(f"UmeFrame's {name} isn't the file Frametop was checked with (sha256 {got[:16]}...)")
        path = os.path.join(dest, name)
        os.makedirs(os.path.dirname(path), mode=0o700, exist_ok=True)
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        with os.fdopen(fd, "wb") as f:
            f.write(data)
    return dest
