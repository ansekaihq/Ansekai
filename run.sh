#!/bin/bash

mkdir -p plugins

cmake -B build -DCMAKE_BUILD_TYPE=Debug 
make -C build -j$(nproc)
cp -r ./build/Anteiku ./