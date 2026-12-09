#!/usr/bin/env bash
set -euo pipefail

here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo=$(cd -- "$here/.." && pwd)
profile=${PS5_PROFILE:-2160p60}
width=$(python3 "$here/profile-info.py" "$profile" width)
height=$(python3 "$here/profile-info.py" "$profile" height)
fps=$(python3 "$here/profile-info.py" "$profile" fps)

if [[ -n ${PS5_PROFILES_ROOT:-} ]]; then
    export PS5_OPENGL_PREFIX=${PS5_OPENGL_PREFIX:-$PS5_PROFILES_ROOT/$profile/gl}
    export PS5_SDL_PREFIX=${PS5_SDL_PREFIX:-$PS5_PROFILES_ROOT/$profile/sdl}
fi

export PS5_PROFILE="$profile"
build=${BUILD_DIR:-$repo/build/ps5-$profile}

require_dir() {
    local name=$1 value=${!1:-}
    if [[ -z $value || ! -d $value ]]; then
        echo "$name must name an existing directory" >&2
        exit 2
    fi
}

require_file() {
    local name=$1 value=${!1:-}
    if [[ -z $value || ! -f $value ]]; then
        echo "$name must name an existing file" >&2
        exit 2
    fi
}

require_dir PS5_NATIVE_TEMPLATE
require_dir PS5_PAYLOAD_SDK
require_dir PS5_OPENGL_PREFIX
require_dir PS5_OPENGL_SOURCE
require_dir PS5_SDL_PREFIX
require_dir PS5_PACBREW_PREFIX

display_header=$PS5_OPENGL_PREFIX/include/ps5_opengl_display.h
if [[ ! -f $display_header ]]; then
    echo "The OpenGL SDK has no verified display-profile header: $display_header" >&2
    exit 2
fi
dynamic_header=$PS5_OPENGL_PREFIX/include/ps5_opengl_display_modes.h
if [[ -f $dynamic_header ]]; then
    grep -q 'eglSetDisplayModePS5' "$dynamic_header" || {
        echo "The runtime-mode OpenGL SDK lacks eglSetDisplayModePS5" >&2
        exit 2
    }
    grep -q 'eglSetDisplayRefreshPS5' "$dynamic_header" || {
        echo "The runtime-mode OpenGL SDK lacks eglSetDisplayRefreshPS5" >&2
        exit 2
    }
else
    grep -Eq "^#define PS5_OPENGL_NATIVE_WIDTH[[:space:]]+$width$" "$display_header" || {
        echo "PS5_OPENGL_PREFIX does not match $profile width ($width)" >&2
        exit 2
    }
    grep -Eq "^#define PS5_OPENGL_NATIVE_HEIGHT[[:space:]]+$height$" "$display_header" || {
        echo "PS5_OPENGL_PREFIX does not match $profile height ($height)" >&2
        exit 2
    }
    grep -Eq "^#define PS5_OPENGL_NATIVE_FPS[[:space:]]+$fps$" "$display_header" || {
        echo "PS5_OPENGL_PREFIX does not match $profile refresh ($fps Hz)" >&2
        exit 2
    }
fi
python3 "$here/verify-sdk-profile.py" "$PS5_SDL_PREFIX" "$width" "$height" "$fps"

PS5_OPENAL_INCLUDE_DIR=${PS5_OPENAL_INCLUDE_DIR:-$PS5_PACBREW_PREFIX/include}
PS5_OPENAL_LIBRARY=${PS5_OPENAL_LIBRARY:-$PS5_PACBREW_PREFIX/lib/libopenal.a}
PS5_JPEG_INCLUDE_DIR=${PS5_JPEG_INCLUDE_DIR:-$PS5_PACBREW_PREFIX/include}
PS5_JPEG_LIBRARY=${PS5_JPEG_LIBRARY:-$PS5_PACBREW_PREFIX/lib/libjpeg.a}
export PS5_OPENAL_INCLUDE_DIR PS5_OPENAL_LIBRARY PS5_JPEG_INCLUDE_DIR PS5_JPEG_LIBRARY
require_dir PS5_OPENAL_INCLUDE_DIR
require_file PS5_OPENAL_LIBRARY
require_dir PS5_JPEG_INCLUDE_DIR
require_file PS5_JPEG_LIBRARY

"$here/prepare-psycross.sh"

cmake -S "$repo/pc_port" -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$here/toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$PS5_OPENGL_PREFIX;$PS5_SDL_PREFIX" \
    "-DCMAKE_EXE_LINKER_FLAGS=-L$PS5_PAYLOAD_SDK/target/lib" \
    -DSDL2_DIR="$PS5_SDL_PREFIX/lib/cmake/SDL2" \
    -DOPENAL_INCLUDE_DIR="$PS5_OPENAL_INCLUDE_DIR" \
    -DOPENAL_LIBRARY="$PS5_OPENAL_LIBRARY" \
    -DJPEG_INCLUDE_DIR="$PS5_JPEG_INCLUDE_DIR" \
    -DJPEG_LIBRARY="$PS5_JPEG_LIBRARY" \
    -DSH_STATIC_MAPS=ON \
    -DSH_BUILD_MAP_DLLS=OFF \
    -DSH_FMV_FFMPEG=OFF \
    -DSH_ENABLE_RETROACHIEVEMENTS=OFF \
    -DSH_SDL3_RUNTIME=OFF \
    -DSH_PS5_DISPLAY_WIDTH="$width" \
    -DSH_PS5_DISPLAY_HEIGHT="$height" \
    -DSH_PS5_DISPLAY_FPS="$fps" \
    -DBUILD_TESTING=OFF

log=$(mktemp)
trap 'rm -f "$log"' EXIT
set +e
cmake --build "$build" --target SilentHillPC --parallel "${BUILD_JOBS:-$(nproc)}" -- -k 0 "$@" >"$log" 2>&1
status=$?
set -e
cat "$log"

# The CMake target is intentionally used as an object graph.  Its ordinary
# executable link can fail because the native-title linker script and imports
# are assembled by make_folder.py in the next step.  A failed compile/archive,
# however, leaves an input missing and must stop the build.
python3 "$here/verify-link-inputs.py" "$build"
if (( status != 0 )); then
    unexpected=$(grep -E '(^|[[:space:]])error:' "$log" | \
        grep -v -e 'prospero-lld' -e 'linker command failed' -e '^ld\.lld: error:' || true)
    if [[ -n $unexpected ]]; then
        echo "$unexpected" >&2
        echo "PS5 compilation failed before the deferred title link" >&2
        exit "$status"
    fi
    echo "Object build complete; the ordinary CMake executable link was deferred to make_folder.py"
fi
