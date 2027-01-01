mkdir -p ../build/linux/386
cd ../build/linux/386

cmake ../../../ -G "Unix Makefiles" -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DARCHIVE_OUTPUT_DIRECTORY=lib/linux/386 -DCMAKE_BUILD_TYPE=Release

make -j 4