"""Puts a game built for the browser and its files together into a folder to upload.

    python tools/pack_web.py --files <folder with the .proj, Assets, ...> --program <folder with Game.js, Game.wasm>
                             --out <folder> --title "My Game" [--page <the project's Web folder>] [--icon <picture.png>]

The editor runs it (`engine export game --target Web`). --out is written anew:
  index.html, isolation.js   the page (Engine/Game/Web; files of --page replace or add to them)
  Game.js, Game.wasm         the program (tools/build_web.sh)
  Game.data, Game.files.json all files of the game (tools/pack_files.py)
  _headers                   the headers threads need, for hosts that read it (Netlify, Cloudflare Pages)
"""
import argparse
import html
import pathlib
import shutil

from pack_files import MARK, pack_files

PAGE = pathlib.Path(__file__).resolve().parent.parent / "Engine" / "Game" / "Web"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("--files", "--program", "--out"):
        parser.add_argument(name, type=pathlib.Path, required=True)
    parser.add_argument("--title", required=True)
    parser.add_argument("--page", type=pathlib.Path)
    parser.add_argument("--icon", type=pathlib.Path)
    options = parser.parse_args()

    out = options.out
    if out.is_dir() and any(out.iterdir()):
        if not (out / MARK).is_file():    # a folder with it is one of ours
            parser.error(f"{out} holds something else than an exported game; empty it first")
        shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=True)

    count, version = pack_files(options.files, out)
    for name in ("Game.js", "Game.wasm"):
        shutil.copyfile(options.program / name, out / name)
        version.update((out / name).read_bytes())

    for page in (PAGE, options.page):
        if page and page.is_dir():
            shutil.copytree(page, out, dirs_exist_ok=True)
    if options.icon:
        shutil.copyfile(options.icon, out / "icon.png")
    index = out / "index.html"
    text = index.read_text(encoding="utf-8")
    for name, value in (("@TITLE@", html.escape(options.title)), ("@ICON@", "icon.png" if options.icon else "data:,"),
                        ("@VERSION@", version.hexdigest()[:12])):
        text = text.replace(name, value)
    index.write_text(text, encoding="utf-8", newline="\n")
    (out / "_headers").write_text("/*\n  Cross-Origin-Opener-Policy: same-origin\n  Cross-Origin-Embedder-Policy: require-corp\n",
                                  encoding="utf-8", newline="\n")
    size = sum(file.stat().st_size for file in out.rglob("*") if file.is_file())
    print(f"Packed {count} files, {size / 1e6:.1f} MB: {out}")


if __name__ == "__main__":
    main()
