md ..\build
md ..\build\windows
md ..\build\windows\amd64
cd ..\build\windows\amd64

cmake ../../../ -G "MinGW Makefiles" -DARCHIVE_OUTPUT_DIRECTORY=lib/windows/amd64 -DCMAKE_BUILD_TYPE=Release

cmake --build . -j 4
