#!/usr/bin/env python3
"""Manage offline AFS generations for the development launcher."""
from pathlib import Path
import os
import re
import shutil
import struct
import tempfile
import uuid

import afs

# These programs always come from the current source build.
SYSTEM_PROGRAMS = frozenset({
    "init.aex", "compositor", "browser", "network", "settings",
    "file-manager.aex", "editor", "terminal", "hello", "readline", "stream", "games",
})


def read_tree(path: Path) -> dict[str, bytes | None]:
    """Read a validated, clean AFS image. Directories have a None value."""
    layout = afs.inspect_image(path)
    tree = {}
    with path.open("rb") as image:
        def visit(block: int, parent: str):
            directory = afs.read_block(image, block)
            count = struct.unpack_from("<I", directory, 8)[0]
            for index in range(2, count):
                at = afs.DIR_HEADER_SIZE + index * afs.DIR_ENTRY_SIZE
                inode, kind, length = struct.unpack_from("<IBB", directory, at)
                name = directory[at + 8:at + 8 + length].decode("utf-8")
                relative = parent + "/" + name if parent else name
                afs.path_components(relative)
                image.seek(layout["inode_start"] * afs.BLOCK_SIZE + (inode - 1) * afs.INODE_SIZE)
                data = image.read(afs.INODE_SIZE)
                size = struct.unpack_from("<Q", data, 32)[0]
                start = struct.unpack_from("<Q", data, 48)[0]
                if kind == 2:
                    tree[relative] = None
                    visit(start, relative)
                else:
                    image.seek(start * afs.BLOCK_SIZE)
                    contents = image.read(size)
                    if len(contents) != size:
                        raise ValueError("truncated AFS file")
                    tree[relative] = contents
        visit(layout["root_dir_block"], "")
    return tree


def merge_trees(old: dict, guest: dict, fresh: dict) -> tuple[dict, list[str]]:
    """Apply guest changes to a new build, retaining newly built programs."""
    result = fresh.copy()
    skipped = []
    changed = {name for name in old.keys() | guest.keys()
               if (name in old) != (name in guest) or old.get(name) != guest.get(name)}
    for name in sorted(changed, key=lambda p: (p.count("/"), p)):
        if name in SYSTEM_PROGRAMS:
            skipped.append(name)
            continue
        # A removed or replaced directory must also remove its descendants.
        if name not in guest or guest[name] is not None:
            for child in list(result):
                if child.startswith(name + "/"):
                    del result[child]
        if name in guest:
            result[name] = guest[name]
        else:
            result.pop(name, None)
    return result, skipped


def write_tree(path: Path, tree: dict, size: int):
    afs.format_image(path, size)
    directories = sorted((n for n, data in tree.items() if data is None),
                         key=lambda n: (n.count("/"), n))
    for name in directories:
        afs.make_dir(path, name)
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        source = Path(tmp) / "file"
        for name, data in sorted(tree.items()):
            if data is not None:
                source.write_bytes(data)
                afs.put_file(path, name, source)
    if read_tree(path) != tree:
        raise ValueError("AFS generation readback differs")


def sync_dir(path: Path):
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def current_generation(state: Path) -> Path | None:
    pointer = state / "CURRENT"
    if not pointer.exists():
        return None
    name = pointer.read_text().strip()
    if not re.fullmatch(r"[0-9a-f]{32}", name):
        raise ValueError("invalid launcher generation pointer")
    generation = state / "generations" / name
    if not (generation / "desktop.afs").is_file() or not (generation / "baseline.afs").is_file():
        raise ValueError("incomplete launcher generation")
    return generation


def prepare(state: Path, fresh: Path, reset: bool = False) -> tuple[Path, list[str]]:
    """Caller must hold the launch lock for the entire guest lifetime."""
    state.mkdir(parents=True, exist_ok=True)
    generations = state / "generations"
    generations.mkdir(exist_ok=True)
    current = current_generation(state)
    new_tree = read_tree(fresh)
    skipped = []
    merged = new_tree
    if current and not reset:
        old_tree = read_tree(current / "baseline.afs")
        guest_tree = read_tree(current / "desktop.afs")
        if old_tree == new_tree:
            return current / "desktop.afs", skipped
        merged, skipped = merge_trees(old_tree, guest_tree, new_tree)
    generation = generations / uuid.uuid4().hex
    generation.mkdir(mode=0o700)
    try:
        shutil.copyfile(fresh, generation / "baseline.afs")
        if merged == new_tree:
            shutil.copyfile(fresh, generation / "desktop.afs")
        else:
            write_tree(generation / "desktop.afs", merged, fresh.stat().st_size)
        for file in generation.iterdir():
            with file.open("rb") as stream:
                os.fsync(stream.fileno())
        sync_dir(generation)
        sync_dir(generations)
        pointer = state / (".current-" + uuid.uuid4().hex)
        with pointer.open("x") as stream:
            stream.write(generation.name + "\n")
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(pointer, state / "CURRENT")
        sync_dir(state)
    except BaseException:
        # Keep an incomplete generation for inspection. CURRENT remains valid.
        raise
    return generation / "desktop.afs", skipped
