cmake -B build
make -C build -j${nproc}
cp -r ./build/Anteiku ./