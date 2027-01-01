cmake_minimum_required(VERSION 3.0.0)

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/../go-qtp/qtp/${ARCHIVE_OUTPUT_DIRECTORY})

add_definitions(-fPIC)

add_subdirectory(${CMAKE_SOURCE_DIR}/../../ ${CMAKE_BINARY_DIR}/qtp/)

