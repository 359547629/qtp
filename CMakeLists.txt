cmake_minimum_required(VERSION 3.0.0)
project(qtp_v2 VERSION 1.0.0)

#FILE(GLOB SRC_LIST_C ${PROJECT_SOURCE_DIR}/qtp/nd_core/*.c ${PROJECT_SOURCE_DIR}/qtp/protocol/*.c)
aux_source_directory(${PROJECT_SOURCE_DIR}/qtp/nd_core SRC_LIB_CORE)
aux_source_directory(${PROJECT_SOURCE_DIR}/qtp/protocol SRC_LIB_PROTOCOL)

include_directories(${PROJECT_SOURCE_DIR}/qtp)

set(LIBRARY_OUTPUT_PATH ${PROJECT_SOURCE_DIR}/lib)

# release”≈ªØ
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG")   

add_subdirectory(openfec)

add_library(qtp ${SRC_LIB_CORE} ${SRC_LIB_PROTOCOL})

target_link_libraries(qtp pthread)
