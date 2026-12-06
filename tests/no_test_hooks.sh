#!/bin/sh
# The plug-in's binaries must not contain file-writing test hooks (development/KIT.md).
#   no_test_hooks.sh <test program (the control)> <plug-in binary>...
# The control has the CheebowAudioKit injection points (its marker is the name of the temporary file they collide with);
# the plug-in has neither those nor 0.1.4's own (".fxtend-collision.tmp").
set -u
control="$1"; shift
KIT=".cheebow-file-faults-collision.tmp"
OLD=".fxtend-collision.tmp"
failed=0
if LC_ALL=C grep -qaF "$KIT" "$control"; then echo "ok   control: the test program has the hooks"
else echo "FAIL control: the marker is not in the test program, so this check proves nothing"; failed=1; fi
for binary in "$@"; do
    if [ ! -f "$binary" ]; then echo "FAIL missing: $binary"; failed=1
    elif LC_ALL=C grep -qaF -e "$KIT" -e "$OLD" "$binary"; then echo "FAIL test hooks in $binary"; failed=1
    else echo "ok   no test hooks: $binary"; fi
done
exit $failed
