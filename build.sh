#!/usr/bin/env bash
set -euo pipefail
mkdir -p build
x86_64-w64-mingw32-windres questions.rc build/questions.o
x86_64-w64-mingw32-g++ -std=c++20 -O2 -Wall -Wextra -Wpedantic -static -municode -mwindows main.cpp build/questions.o -o build/Tupilka.exe -lgdiplus -lgdi32 -lcomctl32 -lcomdlg32 -lshell32 -lshlwapi -lole32 -luuid -lxinput1_4
