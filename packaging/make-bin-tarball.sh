#!/bin/sh
# Builds the release tarball that m3ga-panopticon-bin installs: the program installed under /usr, plus the
# license, in m3ga-panopticon-<version>-x86_64.tar.zst (attach it to the GitHub release, then put its sha256
# in packaging/arch-bin/PKGBUILD). Run from the repository root, with the build dependencies installed.
set -eu
version=$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -n 1)
out=${1:-.}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# The build machine's paths (the home folder, and with it the user's name) stay out of the published program
cargo_home=${CARGO_HOME:-$HOME/.cargo}
maps="-ffile-prefix-map=$work=/build -ffile-prefix-map=$cargo_home=/cargo -ffile-prefix-map=$PWD=/src"
export CFLAGS="${CFLAGS:-} $maps" CXXFLAGS="${CXXFLAGS:-} $maps"
export RUSTFLAGS="${RUSTFLAGS:-} --remap-path-prefix=$HOME=/home --remap-path-prefix=$work=/build --remap-path-prefix=$cargo_home=/cargo --remap-path-prefix=$PWD=/src"
cmake -S . -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$work/build"
DESTDIR="$work/root" cmake --install "$work/build"
cp LICENSE "$work/root/LICENSE"
# nor does the archive record who built it
tar --zstd --owner=0 --group=0 --numeric-owner -C "$work/root" -cf "$out/m3ga-panopticon-$version-x86_64.tar.zst" usr LICENSE
sha256sum "$out/m3ga-panopticon-$version-x86_64.tar.zst"
