"""All files of an exported game in one, for the targets that ship them so (pack_web.py, pack_android.py).

  Game.data         the files, one after the other
  Game.files.json   where each begins: {"size": n, "version": "...", "files": [["/path", begin, length], ...]}
"""
import hashlib
import json

MARK = "Game.files.json"


def pack_files(folder, out):
    """Writes both into out. Returns the number of files and the hash of their names and contents."""
    files, begin, version = [], 0, hashlib.sha256()
    with open(out / "Game.data", "wb") as data:
        for file in sorted(path for path in folder.rglob("*") if path.is_file()):
            content = file.read_bytes()
            files.append(["/" + file.relative_to(folder).as_posix(), begin, len(content)])
            data.write(content)
            version.update(f"{files[-1]}".encode())
            version.update(content)
            begin += len(content)
    index = {"size": begin, "version": version.hexdigest()[:16], "files": files}
    (out / MARK).write_text(json.dumps(index, separators=(",", ":"), ensure_ascii=False), encoding="utf-8")
    return len(files), version
