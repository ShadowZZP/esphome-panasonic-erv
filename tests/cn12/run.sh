#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
# Some macOS Command Line Tools installations omit the SDK libc++ search path.
if [ "$(uname -s)" = Darwin ] && command -v xcrun >/dev/null; then
  sdk=$(xcrun --show-sdk-path)
  export CPLUS_INCLUDE_PATH="${CPLUS_INCLUDE_PATH:+$CPLUS_INCLUDE_PATH:}$sdk/usr/include/c++/v1"
fi
tmp=$(mktemp -d)
trap 'rm -f "$tmp/test" && rmdir "$tmp"' EXIT
for api in LEGACY_UART CURRENT_UART; do
  "${CXX:-c++}" -std=c++17 -D"$api" -Itests/cn12 -Icomponents/panasonic_erv \
    tests/cn12/test.cpp components/panasonic_erv/panasonic_erv.cpp -o "$tmp/test"
  "$tmp/test"
  echo "$api passed"
done
