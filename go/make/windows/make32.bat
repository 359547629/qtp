md ..\build
md ..\build\windows
md ..\build\windows\386
cd ..\build\windows\386

cmake ../../../ -G "MinGW Makefiles" -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DARCHIVE_OUTPUT_DIRECTORY=lib/windows/386 -DCMAKE_BUILD_TYPE=Release

cmake --build . -j 4