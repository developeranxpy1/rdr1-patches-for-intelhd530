#!/usr/bin/env sh
# Build the proxy with Zig 0.17.x (any host OS).
set -e
cd "$(dirname "$0")/../src"
mkdir -p ../dist
zig cc -target x86_64-windows-gnu -shared -O2 -ffreestanding -fno-builtin \
    -fshort-wchar -fno-stack-protector proxy.c proxy.def -o ../dist/d3d12.dll
rm -f ../dist/*.pdb ../dist/*.lib
echo "Built dist/d3d12.dll"
