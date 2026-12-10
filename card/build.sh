#!/bin/sh
# Builds the card firmware: sd2psXtd 1.5.2 with the relay patch on top, one UF2 per board, into
# docs/card/. Needs git and Docker. The sources land in card/src (kept between runs).
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/src
base=dba7a545849a987b4ac73a168296f4efe9341443      # sd2psXtd 1.5.2
tag=1.5.2-link1                                    # what the card then reports as its version
if [ ! -d "$src" ]; then
    git clone https://github.com/sd2psXtd/firmware "$src"
    git -C "$src" checkout -q "$base"
    git -C "$src" submodule update --init --recursive
    # A fixed committer, so that the commit (the card reports its hash) is the same on every machine.
    GIT_COMMITTER_NAME=ps1-link GIT_COMMITTER_EMAIL=ps1-link@users.noreply.github.com \
        git -C "$src" am -q --committer-date-is-author-date "$here"/*.patch
    git -C "$src" tag "$tag"
fi
docker build -q -t ps1link-card-build "$here" >/dev/null
docker run --rm -v "$src":/work -w /work ps1link-card-build sh -c '
    set -e
    git config --global --add safe.directory "*"
    for v in SD2PSX PMC+ PSXMemCard SD2PSXlite PMCZero; do
        b=build-$(echo "$v" | tr A-Z a-z | sed "s/+/plus/")
        cmake -S . -B "$b" -DVARIANT="$v" -DCMAKE_BUILD_TYPE=Release -DPICO_SDK_PATH=/work/ext/pico-sdk >/dev/null
        cmake --build "$b" -j"$(nproc)" >/dev/null
        echo "$v built"
    done'
mkdir -p "$here/../docs/card"
for f in "$src"/build-*/*.uf2; do
    name=$(basename "${f%.uf2}" | sed "s/+/plus/")
    cp "$f" "$here/../docs/card/$name-link.uf2"
done
ls -l "$here/../docs/card"
