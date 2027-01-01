"""Copy only the game's saves from an already paired iPhone. No device writes."""
import hashlib
import json
import os
from pathlib import Path
import re
import zipfile

ROOT = "/Documents/gamedata/dev_hdd0/home/00000001/savedata"
SLOT = re.compile(r"BLJS10001(GAME|REPLAY[0-9]{2}|GHOST[0-9]{2})")
PARTS = {"ICON0.PNG", "ICON1.PAM", "PIC1.PNG", "PARAM.PFD", "PARAM.SFO", "SND0.AT3"}


async def inventory(files):
    """Reject links, non-flat entries and partially written slots."""
    for folder in ["/Documents/gamedata", "/Documents/gamedata/dev_hdd0",
                   "/Documents/gamedata/dev_hdd0/home", ROOT.rsplit("/", 1)[0], ROOT]:
        if (await files.stat(folder))["st_ifmt"] != "S_IFDIR":
            raise ValueError("Expected the game's save folder")
    records = {}
    total = 0
    for slot in sorted(await files.listdir(ROOT)):
        match = SLOT.fullmatch(slot)
        if not match:
            continue
        directory = f"{ROOT}/{slot}"
        if (await files.stat(directory))["st_ifmt"] != "S_IFDIR":
            raise ValueError("Expected a flat save slot")
        main = match[1].rstrip("0123456789")
        parts = set(await files.listdir(directory)) - {".", ".."}
        if main not in parts or not parts <= PARTS | {main}:
            raise ValueError(f"Unexpected or incomplete save slot {slot}")
        for part in sorted(parts):
            name = f"{slot}/{part}"
            stat = await files.stat(f"{ROOT}/{name}")
            size = int(stat["st_size"])
            total += size
            if (stat["st_ifmt"] != "S_IFREG" or size < (1 if part == main else 0)
                    or size > 16 << 20 or total > 512 << 20):
                raise ValueError(f"Unexpected file type or size in {slot}")
            records[name] = (size, stat.get("st_mtime"))
    if not records:
        raise ValueError("No saved profile, replay or ghost found")
    return records


async def save_copy(files, destination):
    """Publish a new verified archive only. Never replace an earlier backup."""
    target = Path(destination)
    if target.suffix.lower() != ".zip":
        raise ValueError("Choose a new ZIP filename")
    if target.exists():
        raise FileExistsError(target)
    before = await inventory(files)
    hashes = {}
    # Exclusive create prevents accidental overwrites. Keep all verification
    # on the original open file handle, including when a transfer is cancelled.
    with target.open("x+b") as output:
        original = os.fstat(output.fileno())
        try:
            with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as archive:
                for name, (size, _) in before.items():
                    data = await files.get_file_contents(f"{ROOT}/{name}")
                    if len(data) != size:
                        raise ValueError("Save changed while reading")
                    path = "savedata/" + name
                    hashes[path] = hashlib.sha256(data).hexdigest()
                    archive.writestr(path, data)
                archive.writestr("SHA256.json", json.dumps(hashes, indent=2))
            if await inventory(files) != before:
                raise ValueError("Save changed while reading")
            with zipfile.ZipFile(output) as archive:
                if json.loads(archive.read("SHA256.json")) != hashes:
                    raise ValueError("Save index mismatch")
                for name, wanted in hashes.items():
                    if hashlib.sha256(archive.read(name)).hexdigest() != wanted:
                        raise ValueError("Save backup verification failed")
            output.flush()
            os.fsync(output.fileno())
            if not os.path.samestat(original, target.lstat()):
                raise ValueError("Backup destination changed while reading")
        except BaseException:
            output.close()
            try:
                if os.path.samestat(original, target.lstat()):
                    target.unlink()
            except FileNotFoundError:
                pass
            raise
    return len({p.split("/")[1] for p in hashes}), len(hashes)
