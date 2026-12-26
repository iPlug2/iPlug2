#!/usr/bin/env bash
set -eo pipefail

# Always work in the Dependencies folder, wherever this is run from
cd "$(dirname "$0")"

# Linux archives hold Skia headers and static libs for one CPU architecture
linux_zip() {
  case "$(uname -m)" in
    x86_64|amd64) echo IPLUG2_DEPS_LINUX_X64 ;;
    aarch64|arm64) echo IPLUG2_DEPS_LINUX_ARM64 ;;
    *) echo "No prebuilt Linux libs for $(uname -m). Run IGraphics/build-skia-linux.sh instead." >&2; exit 1 ;;
  esac
}

if [ "$1" == "" ]; then
  if [ "$(uname)" == "Darwin" ]; then
  ZIP_FILE=IPLUG2_DEPS_MAC
  FOLDER=mac
  elif [ "$(expr substr $(uname -s) 1 5)" == "Linux" ]; then
  ZIP_FILE=$(linux_zip)
  FOLDER=linux
  else
  ZIP_FILE=IPLUG2_DEPS_WIN
  FOLDER=win
  fi
elif [ "$1" == "mac" ]; then
  ZIP_FILE=IPLUG2_DEPS_MAC
  FOLDER=mac
elif [ "$1" == "ios" ]; then
  ZIP_FILE=IPLUG2_DEPS_IOS
  FOLDER=ios
elif [ "$1" == "win" ]; then
  ZIP_FILE=IPLUG2_DEPS_WIN
  FOLDER=win
elif [ "$1" == "linux" ]; then
  ZIP_FILE=$(linux_zip)
  FOLDER=linux
elif [ "$1" == "linux-x64" ]; then
  ZIP_FILE=IPLUG2_DEPS_LINUX_X64
  FOLDER=linux
elif [ "$1" == "linux-arm64" ]; then
  ZIP_FILE=IPLUG2_DEPS_LINUX_ARM64
  FOLDER=linux
else
  echo "Usage: $0 [mac|ios|win|linux|linux-x64|linux-arm64]" >&2
  exit 1
fi

# IPLUG2_DEPS_URL overrides the release, e.g. to test a locally built archive (file:///path/to/dir)
DEPS_URL=${IPLUG2_DEPS_URL:-https://github.com/iPlug2/iPlug2/releases/download/deps-skia-m158}
# Download and unpack first, so a failed download leaves the existing libs in place
rm -rf "$ZIP_FILE" "$ZIP_FILE.zip"
curl -fL -o "$ZIP_FILE.zip" "$DEPS_URL/$ZIP_FILE.zip"
unzip -oq "$ZIP_FILE.zip"

mkdir -p Build

if [ -d Build/$FOLDER ]; then
  echo "Replacing Build/$FOLDER"
  rm -r Build/$FOLDER
fi

# The Linux archive keeps its Skia headers in Build/linux/src
if [ "$FOLDER" != "linux" ] && [ -d Build/src ]; then
  rm -r Build/src
fi

mv "$ZIP_FILE"/* Build

rm -r "$ZIP_FILE" "$ZIP_FILE.zip"
