#!/bin/bash
# Run on the dedicated Linux build machine, never on the live appliance.
set -euo pipefail
[[ $# == 1 ]] || { echo 'Usage: build.sh PREPARED_PI_GEN_DIRECTORY'; exit 2; }
[[ $(uname -s) == Linux ]] || { echo 'Linux build host required; prepare.py can run on macOS.'; exit 2; }
cd "$1"
[[ -f AVB_BUILD_INPUTS.json && -f stage-avb/00-install/files/source.tar ]]
[[ $(id -u) == 0 ]] || { echo 'Run with sudo on the dedicated build host.'; exit 2; }
if systemctl is-active --quiet cocomixer.service; then
 echo 'Refusing to build on a running AV_Banger appliance.'; exit 2
fi
./build.sh
