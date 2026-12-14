#!/usr/bin/env bash
set -eo pipefail

if [ "$1" == "" ]; then
  if [ "$(uname)" == "Darwin" ]; then
  ZIP_FILE=IPLUG2_DEPS_MAC
  FOLDER=mac
  elif [ "$(expr substr $(uname -s) 1 5)" == "Linux" ]; then
  ZIP_FILE=IPLUG2_DEPS_LINUX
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
  ZIP_FILE=IPLUG2_DEPS_LINUX
  FOLDER=linux
fi

# IPLUG2_DEPS_URL overrides the release, e.g. to test a locally built archive (file:///path/to/dir)
DEPS_URL=${IPLUG2_DEPS_URL:-https://github.com/iPlug2/iPlug2/releases/download/deps-skia-m158}
curl -fL -o $ZIP_FILE.zip $DEPS_URL/$ZIP_FILE.zip
if [ ! -d Build ]; then 
  mkdir Build
fi

if [ -d Build/$FOLDER ]; then 
  rm -r Build/$FOLDER
fi

# The Linux archive keeps its Skia headers in Build/linux/src
if [ "$FOLDER" != "linux" ] && [ -d Build/src ]; then 
  rm -r Build/src
fi

unzip -o $ZIP_FILE.zip
mv $ZIP_FILE/* Build

rm -r $ZIP_FILE
rm *.zip