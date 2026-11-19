#!/bin/bash
# Source this file: source tools/env.sh
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")/.." && pwd)"
export NXWEB_ROOT="$ROOT"
export EMSDK_DIR="${EMSDK_DIR:-$HOME/emsdk}"

# Modern cmake/ninja (the Android SDK copies on PATH are too old).
export PATH="/opt/homebrew/bin:$PATH"

if [ -f "$EMSDK_DIR/emsdk_env.sh" ]; then
  # shellcheck disable=SC1091
  source "$EMSDK_DIR/emsdk_env.sh" >/dev/null 2>&1
fi

if [ -d "$ROOT/.venv" ]; then
  # shellcheck disable=SC1091
  source "$ROOT/.venv/bin/activate"
fi

# Prefer emsdk's node if it provides one.
command -v emcc >/dev/null 2>&1 && echo "emcc: $(emcc --version | head -1)"
command -v cmake >/dev/null 2>&1 && echo "cmake: $(cmake --version | head -1)"
