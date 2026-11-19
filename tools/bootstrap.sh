#!/bin/bash
# Install NxWeb's toolchain. Idempotent; safe to re-run.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "$ROOT/tools/versions.env"
cd "$ROOT"

say() { printf '\n\033[1;36m== %s ==\033[0m\n' "$*"; }

say "Python virtual environment + CMake/Ninja/capstone/unicorn"
if [ ! -d .venv ]; then
  python3 -m venv .venv
fi
./.venv/bin/python -m pip install --upgrade pip wheel setuptools
./.venv/bin/pip install -r tools/requirements.txt
echo "cmake: $(./.venv/bin/cmake --version | head -1)"
echo "ninja: $(./.venv/bin/ninja --version)"

say "Emscripten SDK"
if [ ! -d "$EMSDK_DIR" ]; then
  git clone --depth 1 https://github.com/emscripten-core/emsdk.git "$EMSDK_DIR"
fi
(
  cd "$EMSDK_DIR"
  ./emsdk install "$EMSDK_VERSION"
  ./emsdk activate "$EMSDK_VERSION"
)

say "Rust: naga (SPIR-V -> WGSL)"
if ! command -v naga >/dev/null 2>&1; then
  cargo install naga-cli --locked || cargo install naga-cli
fi
naga --version || true

say "Node dependencies"
npm install --no-audit --no-fund

say "Recording resolved versions"
# shellcheck disable=SC1091
source "$EMSDK_DIR/emsdk_env.sh" >/dev/null 2>&1 || true
{
  echo "# Resolved by tools/bootstrap.sh on $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "emcc=$("$EMSDK_DIR/upstream/emscripten/emcc" --version 2>/dev/null | head -1 || echo unknown)"
  echo "cmake=$(./.venv/bin/cmake --version 2>/dev/null | head -1 || echo unknown)"
  echo "ninja=$(./.venv/bin/ninja --version 2>/dev/null || echo unknown)"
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
