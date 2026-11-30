#!/usr/bin/env bash
set -euo pipefail
: "${PLATFORM:?}" "${RELEASE_TAG:?}"
[[ "$PLATFORM" == cachyos || "$PLATFORM" == ubuntu ]]
[[ "$RELEASE_TAG" =~ ^[a-zA-Z0-9][a-zA-Z0-9._-]*$ ]]
[[ $(uname -m) == x86_64 ]]
. /etc/os-release
case "$PLATFORM" in
  cachyos) [[ "$ID" == cachyos ]] ;;
  ubuntu) [[ "$ID" == ubuntu ]] ;;
esac
if [[ -n "$(git status --porcelain)" ]]; then
    echo "Release builds require a clean Git working tree" >&2
    exit 1
fi

commit=$(git rev-parse --verify HEAD)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/source"
git archive "$commit" | tar -x -C "$work/source"

release_version="$RELEASE_TAG"
if [[ "$RELEASE_TAG" == manual-test ]]; then
    release_version="v0.0.0-beta.1"
fi

cmake -S "$work/source" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DORS_ENABLE_ZIP=ON "-DORS_RELEASE_TAG=$release_version"
cmake --build "$work/build" --parallel 4
ctest --test-dir "$work/build" --output-on-failure --no-tests=error -R '^ors-build-version$'

"$work/build/updater/obs-remote-studio-updater" --archive-support
"$work/build/updater/obs-remote-studio-updater" --paired-release-support
mkdir -p "$work/stage/bin/64bit" "$work/stage/updater" dist
install -m755 "$work/build/obs-remote-studio.so" "$work/stage/bin/64bit/"
install -m755 "$work/build/updater/obs-remote-studio-updater" "$work/stage/updater/"
cp "$work/source/LICENSE" \
   "$work/source/LICENSE-GPL-3.0.txt" \
   "$work/source/THIRD_PARTY_NOTICES.md" \
   "$work/source/docs/USER_GUIDE.md" "$work/stage/"
# Record ELF direct dependencies without exporting build-machine paths.
{
  printf 'Plugin direct shared libraries:\n'
  readelf -d "$work/stage/bin/64bit/obs-remote-studio.so" | grep '(NEEDED)'
  printf '\nUpdater direct shared libraries:\n'
  readelf -d "$work/stage/updater/obs-remote-studio-updater" | grep '(NEEDED)'
} > "$work/stage/DEPENDENCIES.txt"
if command -v obs >/dev/null; then obs --version > "$work/stage/BUILD-INFO.txt"; else echo 'OBS version: unavailable' > "$work/stage/BUILD-INFO.txt"; fi
printf 'Platform: %s\nCommit: %s\nTag: %s\n' "$PRETTY_NAME" "$commit" "$RELEASE_TAG" >> "$work/stage/BUILD-INFO.txt"
archive="$PWD/dist/obs-remote-studio-${RELEASE_TAG}-${PLATFORM}-x64.zip"
(cd "$work/stage" && cmake -E tar cf "$archive" --format=zip -- .)
ls -lh "$archive"
