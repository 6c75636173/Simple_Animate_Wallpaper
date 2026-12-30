#!/bin/sh
# Compile FondAnime.exe avec MinGW-w64, sous Windows ou en compilation croisée
set -e
cd "$(dirname "$0")"
P=x86_64-w64-mingw32-
command -v ${P}windres >/dev/null || P=
${P}windres app.rc app.o
# Remplace par un objet vide le manifeste que certains MinGW ajoutent en plus du nôtre
${P}g++ -c -x c++ /dev/null -o default-manifest.o
${P}g++ -B. -Os -s -static -municode -mwindows -Wall -I. fond.cpp app.o -o "${1:-FondAnime.exe}" -lmfplat -lmfuuid -ld3d11 -ldxguid -lole32 -loleaut32 -lshell32 -lcomdlg32 -lwtsapi32 -ldwmapi -ladvapi32 -luser32 -lgdi32 -luuid -lcomctl32 -luxtheme -lshlwapi -lgdiplus
rm app.o default-manifest.o
