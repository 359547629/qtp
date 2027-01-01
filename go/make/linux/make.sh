mkdir -p ../build/linux/amd64
cd ../build/linux/amd64

cmake ../../../ -G "Unix Makefiles"  -DARCHIVE_OUTPUT_DIRECTORY=lib/linux/amd64 -DCMAKE_BUILD_TYPE=Release

make -j 4
