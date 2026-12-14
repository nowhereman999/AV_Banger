#!/bin/sh
# Isolated, silent validation. Only child processes started by this runner stop.
set -eu
exec python3 "$(dirname "$0")/run_tests.py" "$@"
