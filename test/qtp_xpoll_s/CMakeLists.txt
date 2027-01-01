cmake_minimum_required(VERSION 3.0.0)
project(qtp_xpoll_s VERSION 1.0.0)

aux_source_directory(../include/aot_os_core SRC_LIST_CPP)

include_directories(../../qtp)
include_directories(../include)

LINK_DIRECTORIES(../../lib)

set(EXECUTABLE_OUTPUT_PATH ../bin)

# release”≈ªØ
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")

add_executable(qtp_xpoll_s qtp_xpoll_s.cpp ${SRC_LIST_CPP})

target_link_libraries(qtp_xpoll_s qtp)
target_link_libraries(qtp_xpoll_s pthread)
target_link_libraries(qtp_xpoll_s openfec)
