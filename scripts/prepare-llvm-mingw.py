from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PATCHES = (
    ("externals/aacdec/fdk-aac", "fdk-aac.patch"),
    ("externals/openal-soft", "openal-soft.patch"),
)


def main():
    for submodule, filename in PATCHES:
        patch = str(ROOT / "patches" / "llvm-mingw" / filename)
        git = ["git", "-C", str(ROOT / submodule), "apply"]
        if subprocess.run([*git, "--reverse", "--check", patch], capture_output=True).returncode == 0:
            print(f"Already applied: {submodule}")
            continue
        check = subprocess.run([*git, "--check", patch], capture_output=True, text=True)
        if check.returncode:
            raise SystemExit(f"Cannot apply {filename} to {submodule}: {check.stderr}")
        subprocess.run([*git, patch], check=True)
        print(f"Applied: {submodule}")


if __name__ == "__main__":
    main()
