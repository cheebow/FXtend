#!/bin/zsh
# The configuration guards of FXtend, tested: wrong ways of passing options, a forbidden auto-copy and a
# distribution build that would not use the pinned SDK must stop the configuration; the right ways must pass with
# the auto-copy OFF. Only configures: nothing is built, so nothing can be copied.
#
# The cases are those of the series (CheebowAudioKit-Shared, cmake/cheebow_product_guards.sh: the same file tests
# every product). This script finds that file - in the pinned commit of the shared library, or in the local
# checkout given with FXTEND_KIT_DIR - and passes FXtend's option names to it.
#
#   scripts/test_cmake_guards.sh [work folder]     (default: a new temporary folder, removed afterwards)
#   FXTEND_KIT_SDK_REPOSITORY=<URL>  fetch the shared library from there (e.g. file://<local export> before it is published)
#   FXTEND_KIT_DIR=<CheebowAudioKit>  development configurations use this local development checkout
#                                    (-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT); distribution configurations never do
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="${1:-}"
OWN_WORK=0
if [ -z "$WORK" ]; then
    WORK="$(mktemp -d "${TMPDIR:-/tmp}/fxtend-guards.XXXXXX")"
    OWN_WORK=1
fi
mkdir -p "$WORK"
pinned() { sed -n "s/^set(FXTEND_KIT_SDK_$1 \"\([^\"]*\)\".*/\1/p" "$ROOT/CMakeLists.txt" | head -1; }
VERSION="$(pinned VERSION)"
COMMIT="$(pinned COMMIT)"
REPOSITORY="${FXTEND_KIT_SDK_REPOSITORY:-$(pinned REPOSITORY)}"
ARGS=()
if [ -n "${FXTEND_KIT_DIR:-}" ]; then
    DRIVER="$FXTEND_KIT_DIR/cmake/cheebow_product_guards.sh"
    ARGS+=(--kit-dir "$FXTEND_KIT_DIR")
else
    # the driver of the pinned commit (the shared library is small: a full clone)
    rm -rf "$WORK/shared"
    git clone -q "$REPOSITORY" "$WORK/shared" && git -C "$WORK/shared" checkout -q --detach "$COMMIT"
    if [ "$(git -C "$WORK/shared" rev-parse HEAD 2>/dev/null)" != "$COMMIT" ]; then
        echo "FAIL  the shared library at $COMMIT could not be fetched from $REPOSITORY" >&2
        exit 1
    fi
    DRIVER="$WORK/shared/cmake/cheebow_product_guards.sh"
fi
[ -n "${FXTEND_KIT_SDK_REPOSITORY:-}" ] && ARGS+=(--sdk-repository "$FXTEND_KIT_SDK_REPOSITORY")
zsh "$DRIVER" --root "$ROOT" --work "$WORK" --prefix FXTEND --sdk-version "$VERSION" \
    --copy FXTEND_COPY_PLUGIN_AFTER_BUILD --tests FXTEND_BUILD_TESTS \
    --dependency JUCE --dependency rubberband --dependency Catch2 "${ARGS[@]}"
code=$?
rm -rf "$WORK/shared"
[ $OWN_WORK -eq 1 ] && rm -rf "$WORK"
exit $code
