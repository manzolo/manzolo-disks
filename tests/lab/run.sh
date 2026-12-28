#!/bin/bash
# The tool tried for real, in a virtual machine that is thrown away: every way of copying, on
# disks of every kind, and what is left when a copy is stopped. About a thousand checks.
#
#   tests/lab/run.sh [SECTION...]      default: all; the names are in the "want" lines of disk-clone.cases
#
# It stands on the lab of BashCollection (tests/lab/lab.sh, "prepare" first), which other tools use
# too: BASHCOLLECTION tells where that checkout is. LAB_SLOT=a: a run beside another.
set -uo pipefail
HERE=$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")
LAB=${BASHCOLLECTION:-$HOME/Workspaces/BashCollection}/tests/lab/lab.sh
[ -f "$LAB" ] || { echo "the lab of BashCollection is not at $LAB: set BASHCOLLECTION" >&2; exit 1; }
LAB_SUITES=$HERE LAB_SOURCE=$(cd "$HERE/../.." && pwd) ONLY="$*" exec "$LAB" run disk-clone
