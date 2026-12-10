#!/bin/sh
# Builds the agent and the installer that carries it: patcher/ps1link-stub.psexe.
#   ./build.sh            with mipsel-linux-gnu-gcc and python3 on this machine
#   ./build.sh docker     inside a Debian container (nothing to install but Docker)
set -e
here=$(cd "$(dirname "$0")" && pwd)
if [ "$1" = docker ]; then
    exec docker run --rm -v "$here/..":/work -w /work/agent debian:bookworm sh -c \
        'apt-get update -qq && apt-get install -y -qq --no-install-recommends gcc-mipsel-linux-gnu python3 >/dev/null && ./build.sh'
fi
gcc=${GCC:-mipsel-linux-gnu-gcc}
mkdir -p "$here/build"
"$here/build_agent.sh" "$gcc" "$here/build/agent.bin"
"$here/build_stub.sh" "$gcc" "$here/build/agent.bin" python3 "$here/build/ps1link-stub.psexe"
cp "$here/build/ps1link-stub.psexe" "$here/../patcher/ps1link-stub.psexe"
echo "patcher/ps1link-stub.psexe written"
