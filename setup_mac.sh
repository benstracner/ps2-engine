#!/bin/bash
# One-time Mac setup: Homebrew libraries, Python packages, PS2DEV toolchain. Installs the toolchain into ~/ps2dev (no sudo). arm64 build.
# If Homebrew says "unknown or unsupported macOS version", run `brew update` first.
set -e
cd "$(dirname "$0")"
command -v brew >/dev/null || { echo "Install Homebrew first: https://brew.sh"; exit 1; }
xcode-select -p >/dev/null 2>&1 || { xcode-select --install; echo "Re-run this script once the Command Line Tools are installed."; exit 1; }
brew install libomp gmp mpfr libmpc isl python@3
python3 -m venv .venv && .venv/bin/pip install numpy scipy pillow
source env.sh
if [ ! -x "$PS2DEV/ee/bin/mips64r5900el-ps2-elf-gcc" ]; then
  mkdir -p "$PS2DEV"
  curl -fL -o /tmp/ps2dev.tar.gz https://github.com/ps2dev/ps2dev/releases/download/latest/ps2dev-macos-latest.tar.gz
  tar -xf /tmp/ps2dev.tar.gz --strip-components 1 -C "$PS2DEV"
  xattr -dr com.apple.quarantine "$PS2DEV" 2>/dev/null || true
fi
file "$PS2DEV/ee/bin/mips64r5900el-ps2-elf-gcc"
"$PS2DEV/ee/bin/mips64r5900el-ps2-elf-gcc" --version | head -1
echo "Done. Next: source .venv/bin/activate && source env.sh && make -C interior && ./run.sh interior"
