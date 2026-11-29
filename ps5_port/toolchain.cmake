set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

foreach(_required PS5_NATIVE_TEMPLATE PS5_PAYLOAD_SDK PS5_OPENGL_PREFIX PS5_SDL_PREFIX)
    if(NOT DEFINED ENV{${_required}} OR "$ENV{${_required}}" STREQUAL "")
        message(FATAL_ERROR "${_required} is required by the PS5 toolchain")
    endif()
endforeach()

set(_native "$ENV{PS5_NATIVE_TEMPLATE}")
set(_compiler "$ENV{PS5_PROSPERO_CLANG}")
if(_compiler STREQUAL "")
    set(_compiler "${_native}/tooling/prospero-clang18")
endif()
if(NOT EXISTS "${_compiler}")
    message(FATAL_ERROR "PS5 compiler wrapper not found: ${_compiler}")
endif()

set(CMAKE_C_COMPILER "${_compiler}")
set(CMAKE_CXX_COMPILER "${_compiler}")
set(CMAKE_AR llvm-ar)
set(CMAKE_RANLIB llvm-ranlib)

set(_ps5_common "-I${CMAKE_CURRENT_LIST_DIR}/shim -I$ENV{PS5_PAYLOAD_SDK}/target/include -D__PROSPERO__ -DSH_PS5 -DSDL_MAIN_HANDLED=1 -fPIC -fno-omit-frame-pointer")
set(CMAKE_C_FLAGS_INIT "${_ps5_common} -Wno-implicit-function-declaration -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-incompatible-function-pointer-types")
set(CMAKE_CXX_FLAGS_INIT "${_ps5_common}")

list(APPEND CMAKE_PREFIX_PATH
    "$ENV{PS5_OPENGL_PREFIX}"
    "$ENV{PS5_SDL_PREFIX}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)

set(SH_PS5 TRUE CACHE BOOL "Build native PS5 title" FORCE)
