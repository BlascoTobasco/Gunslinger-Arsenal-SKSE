cmake_minimum_required(VERSION 3.21)

project(
    Gunslinger
    VERSION 3.3.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT DEFINED COMMONLIBSSE_PATH)
    if(DEFINED ENV{COMMONLIBSSE_PATH})
        set(COMMONLIBSSE_PATH "$ENV{COMMONLIBSSE_PATH}")
    else()
        set(COMMONLIBSSE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG")
    endif()
endif()

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "Build with Skyrim VR support")
add_subdirectory("${COMMONLIBSSE_PATH}" CommonLibSSE EXCLUDE_FROM_ALL)
include("${COMMONLIBSSE_PATH}/cmake/CommonLibSSE.cmake")

find_package(spdlog CONFIG REQUIRED)
find_package(fmt CONFIG REQUIRED)
find_package(minhook CONFIG REQUIRED)

set(SOURCES
    src/PCH.h
    src/Config.h
    src/Config.cpp
    src/Forms.h
    src/Forms.cpp
    src/Ballistics.h
    src/Ballistics.cpp
    src/Perks.h
    src/Perks.cpp
    src/AutoLoader.h
    src/AutoLoader.cpp
    src/Trigger.h
    src/Trigger.cpp
    src/V4Weapons.h
    src/V4Weapons.cpp
    src/main.cpp
)

add_commonlibsse_plugin(${PROJECT_NAME}
    AUTHOR "Gunslinger"
    VERSION ${PROJECT_VERSION}
    USE_ADDRESS_LIBRARY
    SOURCES ${SOURCES}
)

target_link_libraries(${PROJECT_NAME}
    PRIVATE
        CommonLibSSE::CommonLibSSE
        spdlog::spdlog
        fmt::fmt
        minhook::minhook
)

target_precompile_headers(${PROJECT_NAME}
    PRIVATE
        src/PCH.h
)

target_include_directories(${PROJECT_NAME}
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(${PROJECT_NAME}
    PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
)
