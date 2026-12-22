import argparse
from pathlib import Path
import re
import zipfile


ROOT = Path(__file__).resolve().parents[1]
RUNTIME_FILES = ("libc++.dll", "libunwind.dll", "libwinpthread-1.dll", "steam_api64.dll")


def main():
    parser = argparse.ArgumentParser(description="Package a portable Windows x64 community build.")
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--runtime-dir", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9.-]+)?", args.version):
        parser.error("version must be a version such as 0.2.0")

    files = {
        "JoJo EoH.exe": args.executable,
        "recomplauncher.json": ROOT / "recomplauncher.json",
        "steam_appid.txt": ROOT / "steam_appid.txt",
        "LICENSE": ROOT / "LICENSE",
        "CHANGELOG.md": ROOT / "CHANGELOG.md",
    }
    files.update({name: args.runtime_dir / name for name in RUNTIME_FILES})
    files.update({f"LICENSES/{path.name}": path for path in (ROOT / "LICENSES").glob("*.txt")})
    for path in files.values():
        if not path.is_file():
            parser.error(f"missing package file: {path}")

    output = args.output or Path(f"JoJo-EoH-Community-{args.version}-Windows-x64.zip")
    with zipfile.ZipFile(output, "x", zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for name, path in files.items():
            archive.write(path, name)
        archive.writestr("README.txt", """JoJo EoH PC Community Edition

Run JoJo EoH.exe and place your own decrypted CUSA04909 game files in
game_data/CUSA04909/ with eboot.bin and sce_sys directly inside. The European
version (CUSA04909) is recommended for now. CUSA02631 and CUSA03027 are accepted
for testing, in a folder with that name.

With RecompLauncher, select the decrypted game folder in Easy Setup.
Steam is used for online features. Vulkan 1.3 compatible graphics are required.

Source: https://github.com/unreaadable/JoJo-EoH-pc-port
""")
    print(output.resolve())


if __name__ == "__main__":
    main()
