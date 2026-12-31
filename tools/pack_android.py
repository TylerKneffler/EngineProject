"""Puts a game built for Android and its files together into an app to install (.apk).

tools/build_android.sh runs it with the Android SDK's own programs (`--pack <arguments>`):

    --files <folder>       the .proj, Assets, VulkanShaders, ...
    --program <folder>     lib/<abi>/libGame.so and java/ (tools/build_android.sh --out)
    --out <file.apk>       written anew
    --id com.studio.game   the app id; --title "My Game"
    [--orientation Landscape|Portrait|Any] [--icon <picture.png>] [--page <the project's Android folder>]
    [--version-name 1.2 --version-code 12]
    [--signing <file>]     who made it: keystore=<path>, alias=<name>, password=<text>, one a line.
                           Keep it, and the keystore, outside the project and git.

Without --signing the app is a test build: signed with a key of this computer, open to debuggers,
refused by shops. The project's Android folder can replace AndroidManifest.xml and add to res/.
"""
import argparse
import html
import os
import pathlib
import shutil
import subprocess
import tempfile
import time
import zipfile

from pack_files import pack_files

APP = pathlib.Path(__file__).resolve().parent.parent / "Engine" / "Game" / "Android"
MIN_SDK, TARGET_SDK = 29, 36
ORIENTATIONS = {"Landscape": ("sensorLandscape", "LandscapeLeft LandscapeRight"), "Portrait": ("sensorPortrait", "Portrait"),
                "Any": ("fullUser", "LandscapeLeft LandscapeRight Portrait PortraitUpsideDown")}


def run(*command, **options):
    result = subprocess.run([str(part) for part in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **options)
    if result.returncode:
        raise SystemExit(f"{pathlib.Path(str(command[0])).name} failed:\n{result.stdout}")
    return result.stdout


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")


def resources(res, options):
    """The app's name, look, icon and what a backup leaves out."""
    name = html.escape(options.title, quote=False).replace("\\", "\\\\").replace("'", "\\'").replace('"', '\\"')
    write(res / "values/strings.xml", f'<resources><string name="app_name" formatted="false">{name}</string></resources>\n')
    write(res / "values/styles.xml", """<resources>
    <color name="icon_background">#000000</color>
    <style name="GameTheme" parent="android:Theme.NoTitleBar.Fullscreen">
        <item name="android:windowBackground">@android:color/black</item>
        <item name="android:windowLayoutInDisplayCutoutMode">shortEdges</item>
    </style>
</resources>
""")
    # The game's own files come with the app; only what the player saved is worth keeping.
    write(res / "xml/backup.xml", '<full-backup-content><include domain="file" path="saves/" /></full-backup-content>\n')
    write(res / "xml/backup_rules.xml", '<data-extraction-rules><cloud-backup><include domain="file" path="saves/" /></cloud-backup>'
          '<device-transfer><include domain="file" path="saves/" /></device-transfer></data-extraction-rules>\n')
    if options.icon:
        (res / "mipmap-xxxhdpi").mkdir(parents=True)
        shutil.copyfile(options.icon, res / "mipmap-xxxhdpi/ic_picture.png")
        # Every maker cuts icons to a shape of its own; the middle two thirds are always seen.
        write(res / "mipmap-anydpi-v26/ic_launcher.xml", """<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@color/icon_background" />
    <foreground><inset android:drawable="@mipmap/ic_picture" android:inset="16.7%" /></foreground>
</adaptive-icon>
""")
    if options.page and (options.page / "res").is_dir():
        shutil.copytree(options.page / "res", res, dirs_exist_ok=True)


def signing(options, tools):
    """The arguments for apksigner, its environment, and whether this is a test build."""
    if options.signing:
        lines = (line.split("=", 1) for line in options.signing.read_text(encoding="utf-8").splitlines() if "=" in line)
        values = {key.strip(): value.strip() for key, value in lines}
        lacks = [key for key in ("keystore", "alias", "password") if not values.get(key)]
        if lacks:
            raise SystemExit(f"{options.signing} lacks {', '.join(lacks)} (keystore=, alias=, password=, one a line).")
        keystore, alias, password = values["keystore"], values["alias"], values["password"]
        if len(keystore) > 2 and keystore[1] == ":":     # as Windows writes it
            keystore = f"/mnt/{keystore[0].lower()}{keystore[2:]}".replace("\\", "/")
    else:
        keystore, alias, password = options.sdk / "test.keystore", "test", "android"   # what every test key has
        if not keystore.is_file():
            run("keytool", "-genkeypair", "-keystore", keystore, "-storepass", password, "-keypass", password, "-alias", alias,
                "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000", "-dname", "CN=Test")
    return (["--ks", keystore, "--ks-key-alias", alias, "--ks-pass", "env:KEY_PASSWORD", "--key-pass", "env:KEY_PASSWORD"],
            {**os.environ, "KEY_PASSWORD": password}, not options.signing)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("--sdk", "--files", "--program", "--out"):
        parser.add_argument(name, type=pathlib.Path, required=True)
    for name in ("--id", "--title"):
        parser.add_argument(name, required=True)
    for name in ("--icon", "--page", "--signing"):
        parser.add_argument(name, type=pathlib.Path)
    parser.add_argument("--orientation", choices=ORIENTATIONS, default="Landscape")
    # A phone takes no older app over a newer one. Hours, as 2026123017.
    parser.add_argument("--version-code", type=int, default=int(time.strftime("%Y%m%d%H", time.gmtime())))
    parser.add_argument("--version-name", default=time.strftime("%Y.%m.%d", time.gmtime()))
    options = parser.parse_args()

    tools = sorted((options.sdk / "build-tools").iterdir())[-1]
    platform = options.sdk / "platforms" / f"android-{TARGET_SDK}" / "android.jar"
    keys, environment, test = signing(options, tools)
    with tempfile.TemporaryDirectory() as folder:
        work = pathlib.Path(folder)
        assets, res, classes, dex = (work / name for name in ("assets", "res", "classes", "dex"))
        for each in (assets, res, classes, dex):
            each.mkdir()
        count, _ = pack_files(options.files, assets)
        resources(res, options)

        own = options.page / "AndroidManifest.xml" if options.page else None
        manifest = (own if own and own.is_file() else APP / "AndroidManifest.xml").read_text(encoding="utf-8")
        screen, sdl = ORIENTATIONS[options.orientation]
        for name, value in (("@APP_ID@", options.id), ("@ORIENTATIONS@", sdl), ("@SCREEN_ORIENTATION@", screen),
                            ("@ICON@", "@mipmap/ic_launcher" if options.icon else "@android:drawable/sym_def_app_icon")):
            manifest = manifest.replace(name, value)
        write(work / "AndroidManifest.xml", manifest)

        sources = [*(options.program / "java").rglob("*.java"), *APP.glob("*.java")]
        if options.page:
            sources += options.page.rglob("*.java")
        run("javac", "-nowarn", "-source", "17", "-target", "17", "-encoding", "UTF-8", "-classpath", platform, "-d", classes, *sources)
        run(tools / "d8", "--release", "--min-api", MIN_SDK, "--lib", platform, "--output", dex, *classes.rglob("*.class"))

        run(tools / "aapt2", "compile", "--dir", res, "-o", work / "res.zip")
        run(tools / "aapt2", "link", "-I", platform, "--manifest", work / "AndroidManifest.xml", "-A", assets, "-o", work / "bare.apk",
            "--min-sdk-version", MIN_SDK, "--target-sdk-version", TARGET_SDK, "--version-code", options.version_code,
            "--version-name", options.version_name, *(["--debug-mode"] if test else []), work / "res.zip")
        with zipfile.ZipFile(work / "bare.apk", "a", zipfile.ZIP_DEFLATED) as apk:
            for file in sorted(dex.glob("*.dex")):
                apk.write(file, file.name)
            # Not compressed: Android then runs them from the package, without a copy.
            for file in sorted((options.program / "lib").rglob("*.so")):
                apk.write(file, file.relative_to(options.program).as_posix(), zipfile.ZIP_STORED)
        run(tools / "zipalign", "-f", "-P", "16", "4", work / "bare.apk", work / "aligned.apk")
        run(tools / "apksigner", "sign", *keys, "--out", work / "signed.apk", work / "aligned.apk", env=environment)
        options.out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(work / "signed.apk", options.out)
    print(f"Packed {count} files, {options.out.stat().st_size / 1e6:.1f} MB, version {options.version_name} ({options.version_code}), "
          f"{'a test build' if test else 'signed'}: {options.out}")


if __name__ == "__main__":
    main()
