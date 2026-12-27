cmake_minimum_required(VERSION 3.18)
project(LyricsDigger LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(ANDROID)
    add_library(lyricsdigger SHARED
        cpp/metadata.cpp
        cpp/lyrics.cpp
        cpp/jni_bridge.cpp
    )
    target_include_directories(lyricsdigger PRIVATE cpp)
    target_compile_options(lyricsdigger PRIVATE
        -Oz
        -ffunction-sections
        -fdata-sections
        -fvisibility=hidden
        -fno-exceptions
        -fno-rtti
        -Wall
        -Wextra
        -Wno-unused-parameter
    )
    target_link_options(lyricsdigger PRIVATE
        -Wl,--gc-sections
        -Wl,--exclude-libs,ALL
        -Wl,-z,max-page-size=16384
        -s
    )
else()
    add_executable(self_test
        cpp/metadata.cpp
        cpp/lyrics.cpp
        tests/self_test.cpp
    )
    target_include_directories(self_test PRIVATE cpp)
    target_compile_options(self_test PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
endif()
