#!/usr/bin/env bash
# Runs the Python tests of the call split's build side (jet2/port/calls/*.py and jet2/port/build/calls_step.py). In
# WSL, from anywhere:
#   bash jet2/port/tests/calls/run_py.sh
#
# JET2 names the user's Jet2 clone (read only); the tests of the patched files are skipped without it, and the tests
# that assemble or compile without VitaSDK (VITASDK, default /usr/local/vitasdk). The tests write only to temporary
# folders.
set -eu

tests_dir="$(cd "$(dirname "$0")" && pwd)"
export PYTHONDONTWRITEBYTECODE=1
export JET2="${JET2:-/mnt/c/Users/jaylo/jsrf-ref/Jet2}"
python3 -m unittest discover -s "$tests_dir" -p 'test_*.py' -v
