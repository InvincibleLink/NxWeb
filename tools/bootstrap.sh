#!/bin/bash
# Install NxWeb's toolchain. Idempotent; safe to re-run.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "$ROOT/tools/versions.env"
cd "$ROOT"

say() { printf '\n\033[1;36m== %s ==\033[0m\n' "$*"; }

say "Homebrew: modern CMake and Ninja"
if ! command -v /opt/homebrew/bin/cmake >/dev/null 2>&1; then
  HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_INSTALL_CLEANUP=1 brew install cmake ninja
else
  echo "cmake: $(/opt/homebrew/bin/cmake --version | head -1)"
fi
if ! command -v /opt/homebrew/bin/ninja >/dev/null 2>&1; then
  HOMEBREW_NO_AUTO_UPDATE=1 brew install ninja
else
  echo "ninja: $(/opt/homebrew/bin/ninja --version)"
fi

say "Emscripten SDK"
if [ ! -d "$EMSDK_DIR" ]; then
  git clone --depth 1 https://github.com/emscripten-core/emsdk.git "$EMSDK_DIR"
fi
(
  cd "$EMSDK_DIR"
  ./emsdk install "$EMSDK_VERSION"
  ./emsdk activate "$EMSDK_VERSION"
)

say "Python virtual environment"
if [ ! -d .venv ]; then
  python3 -m venv .venv
fi
./.venv/bin/python -m pip install --upgrade pip wheel
./.venv/bin/pip install -r tools/requirements.txt

say "Rust: naga (SPIR-V -> WGSL)"
if ! command -v naga >/dev/null 2>&1; then
  cargo install naga-cli --locked || cargo install naga-cli
fi
naga --version || true

say "Node dependencies"
npm install --no-audit --no-fund

say "Recording resolved versions"
source "$EMSDK_DIR/emsdk_env.sh" >/dev/null 2>&1 || true
{
  echo "# Resolved by tools/bootstrap.sh on $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "emcc=$("$EMSDK_DIR/upstream/emscripten/emcc" --version 2>/dev/null | head -1 || echo unknown)"
  echo "cmake=$(/opt/homebrew/bin/cmake --version 2>/dev/null | head -1 || echo unknown)"
  echo "ninja=$(/opt/homebrew/bin/ninja --version 2>/dev/null || echo unknown)"
  echo "node=$(node --version)"
  echo "npm=$(npm --version)"
  echo "python=$(.venv/bin/python -V 2>&1)"
  echo "capstone=$(.venv/bin/python -c 'import capstone;print(capstone.__version__)' 2>/dev/null || echo unknown)"
  echo "unicorn=$(.venv/bin/python -c 'import unicorn;print(unicorn.__version__)' 2>/dev/null || echo unknown)"
  echo "naga=$(naga --version 2>/dev/null || echo unknown)"
  echo "dotnet=$(dotnet --version 2>/dev/null || echo absent)"
  echo "cargo=$(cargo --version 2>/dev/null || echo absent)"
} > docs/versions.lock

say "Done. Now: source tools/env.sh && npm run build:spike && npm test"
