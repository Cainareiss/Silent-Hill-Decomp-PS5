#!/usr/bin/env python3
import json
import os
import re
import shlex
import secrets
from trace_symbols import write_symbols
import shutil
import subprocess
import sys
from pathlib import Path


def required_env_path(name):
    value = os.environ.get(name)
    if not value:
        raise SystemExit(f"set {name} to an existing dependency path")
    path = Path(value)
    if not path.is_dir():
        raise SystemExit(f"{name} is not a directory: {path}")
    return path


HERE = Path(__file__).resolve().parent
REPO = HERE.parent
revision_header = (HERE / "shim/ps5_revision.h").read_text()
revision_match = re.search(r"^#define SH_PS5_REVISION ([1-9][0-9]{0,2})$", revision_header, re.MULTILINE)
if not revision_match:
    raise SystemExit("Expected a PS5 build revision between 1 and 999 in ps5_revision.h")
REVISION = int(revision_match.group(1))
PROFILE = os.environ.get("PS5_PROFILE", "2160p60")
PROFILES = json.loads((HERE / "profiles.json").read_text())
if PROFILE not in PROFILES:
    raise SystemExit(f"unsupported PS5_PROFILE: {PROFILE}")
PROFILE_DATA = PROFILES[PROFILE]
DISPLAY_WIDTH = int(PROFILE_DATA["width"])
DISPLAY_HEIGHT = int(PROFILE_DATA["height"])
DISPLAY_FPS = int(PROFILE_DATA["fps"])
TITLE_ID = PROFILE_DATA["title_id"]
TITLE_NAME = "Silent Hill PS5"
BUILD = Path(os.environ.get("BUILD_DIR", REPO / f"build/ps5-{PROFILE}"))
GL_SOURCE = required_env_path("PS5_OPENGL_SOURCE")
PROFILES_ROOT = os.environ.get("PS5_PROFILES_ROOT")
GL_PREFIX_VALUE = os.environ.get(
    "PS5_OPENGL_PREFIX",
    str(Path(PROFILES_ROOT) / PROFILE / "gl") if PROFILES_ROOT else "",
)
SDL_PREFIX_VALUE = os.environ.get(
    "PS5_SDL_PREFIX",
    str(Path(PROFILES_ROOT) / PROFILE / "sdl") if PROFILES_ROOT else "",
)
if not GL_PREFIX_VALUE or not SDL_PREFIX_VALUE:
    raise SystemExit("set PS5_OPENGL_PREFIX/PS5_SDL_PREFIX or PS5_PROFILES_ROOT")
GL_PREFIX = Path(GL_PREFIX_VALUE)
SDL_PREFIX = Path(SDL_PREFIX_VALUE)
TEMPLATE = required_env_path("PS5_NATIVE_TEMPLATE")
PAYLOAD_SDK = required_env_path("PS5_PAYLOAD_SDK")
PACBREW_PREFIX = required_env_path("PS5_PACBREW_PREFIX")
OUT = Path(sys.argv[1]) if len(sys.argv) > 1 else REPO / f"build/ps5-folder-{PROFILE}"
PRESENTATION_FILES = ("icon0.png", "pic0.dds", "pic1.dds", "snd0.at9")


def run(*args, **kw):
    return subprocess.run([str(a) for a in args], check=True, **kw)


def copy_tree_if_present(source, destination):
    if source.is_dir():
        shutil.copytree(source, destination, dirs_exist_ok=True)


def verify_display_profile():
    header = GL_PREFIX / "include/ps5_opengl_display.h"
    if not header.is_file():
        raise SystemExit(f"missing OpenGL display profile: {header}")
    dynamic_header = GL_PREFIX / "include/ps5_opengl_display_modes.h"
    if dynamic_header.is_file():
        dynamic_text = dynamic_header.read_text()
        for symbol in ("eglSetDisplayModePS5", "eglSetDisplayRefreshPS5"):
            if symbol not in dynamic_text:
                raise SystemExit(f"runtime-mode OpenGL SDK lacks {symbol}")
    else:
        text = header.read_text()
        expected_defines = {
            "PS5_OPENGL_NATIVE_WIDTH": DISPLAY_WIDTH,
            "PS5_OPENGL_NATIVE_HEIGHT": DISPLAY_HEIGHT,
            "PS5_OPENGL_NATIVE_FPS": DISPLAY_FPS,
        }
        for name, expected in expected_defines.items():
            match = re.search(rf"^#define\s+{name}\s+(\d+)\s*$", text, re.MULTILINE)
            if not match or int(match.group(1)) != expected:
                raise SystemExit(f"OpenGL SDK does not match {PROFILE}: {name} != {expected}")

    receipt = SDL_PREFIX / "share/SDL2/receipt.json"
    if not receipt.is_file():
        raise SystemExit(f"missing SDL2 profile receipt: {receipt}")
    actual = json.loads(receipt.read_text()).get("display_profile")
    expected = {"width": DISPLAY_WIDTH, "height": DISPLAY_HEIGHT, "fps": DISPLAY_FPS}
    if actual != expected:
        raise SystemExit(f"SDL2 profile mismatch: expected {expected}, found {actual}")


def link_inputs():
    line = run("ninja", "-C", BUILD, "-t", "commands", "SilentHillPC",
               capture_output=True, text=True).stdout.strip().splitlines()[-1]
    objs, archives = [], []
    for tok in shlex.split(line):
        if tok.endswith((".o", ".obj")) and not tok.startswith("-"):
            objs.append(BUILD / tok)
        elif tok.endswith(".a"):
            archives.append(Path(tok) if tok.startswith("/") else BUILD / tok)
    return objs, archives


def verify_trace_io(objs):
    # The game links PS1 memory-card functions with these POSIX names.
    # Check both objects before --wrap and the final link hide their imports.
    reserved = {"open", "write", "read", "close", "rename", "lseek", "pwrite"}
    blocked = reserved | {"__real_" + name for name in reserved}
    blocked |= {"mmap", "msync", "munmap", "freopen"}
    for source, required in (
        ("ps5_trace.c", {"sceKernelOpen", "sceKernelWrite", "__real_fopen"}),
        ("ps5_journal.c", {"sceKernelPwrite"}),
    ):
        obj, = [p for p in objs if p.name in (source + ".obj", source + ".o")]
        listing = run("llvm-nm", "--undefined-only", obj, capture_output=True, text=True).stdout
        imports = {line.split()[-1] for line in listing.splitlines() if line.strip()}
        unsafe, missing = imports & blocked, required - imports
        if unsafe or missing:
            raise SystemExit(f"{source}: conflicting={sorted(unsafe)}, missing={sorted(missing)}")


def main():
    verify_display_profile()
    presentation = None
    if os.environ.get("PS5_PRESENTATION_DIR"):
        presentation = required_env_path("PS5_PRESENTATION_DIR").resolve()
        if presentation.is_relative_to(OUT.resolve()):
            raise SystemExit("PS5_PRESENTATION_DIR must be outside the packaging work directory")
        for name in PRESENTATION_FILES:
            if not (presentation / name).is_file():
                raise SystemExit(f"missing presentation file: {presentation / name}")
        run("bash", TEMPLATE / "tools/validate-assets.sh", presentation)
    if OUT.exists():
        shutil.rmtree(OUT)
    objs, archives = link_inputs()
    verify_trace_io(objs)
    OUT.mkdir(parents=True)
    for d in ("runtime", "sce_sys", "tooling", "tools"):
        shutil.copytree(TEMPLATE / d, OUT / d)
    if presentation:
        for name in PRESENTATION_FILES:
            shutil.copyfile(presentation / name, OUT / "sce_sys" / name)
    # The native title builder is linked on the host and uses the clean-room
    # template's pinned zlib. Keep that dependency beside the copied tools;
    # only the Payload SDK is replaced below with the selected target SDK.
    zlib = TEMPLATE / ".deps/native/zlib"
    if not zlib.is_dir():
        raise SystemExit(f"missing native builder zlib dependency: {zlib}")
    shutil.copytree(zlib, OUT / ".deps/native/zlib", symlinks=True)
    sdk = OUT / ".deps/native/ps5-payload-sdk"
    sdk.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(PAYLOAD_SDK, sdk, symlinks=True)
    for d in ("src", "vendor", "build/native-imports"):
        (OUT / d).mkdir(parents=True)
    for n in ("runtime_shims.c", "app_heap.c"):
        shutil.copy2(GL_SOURCE / "native-app" / n, OUT / "src" / n)
    # libc.a now supplies working mkstemps/openlog implementations. Keep the
    # renderer fallbacks weak so the full target libc wins when it is linked.
    runtime_shims = OUT / "src/runtime_shims.c"
    shim_text = runtime_shims.read_text()
    for old, new in (("int mkstemps(", "__attribute__((weak)) int mkstemps("),
                     ("void openlog(", "__attribute__((weak)) void openlog(")):
        if shim_text.count(old) != 1:
            raise SystemExit(f"unexpected ps5-opengl runtime shim: {old}")
        shim_text = shim_text.replace(old, new)
    build_id = secrets.token_hex(16)
    (OUT / "src/trace_id.c").write_text(f'const char ps5_trace_build_id[] = "{build_id}";\n')
    assert_hook = '  fprintf(stderr, "assertion failed:'
    if shim_text.count(assert_hook) != 1:
        raise SystemExit("unexpected runtime assertion handler")
    shim_text = shim_text.replace(assert_hook,
        '  extern void ps5_trace_assert(const char*, const char*, int, const char*);\n'
        '  ps5_trace_assert(function, file, line, expression);\n' + assert_hook)
    runtime_shims.write_text(shim_text)
    shutil.copy2(OUT / "tooling/native/ps5-pie.ld", OUT / "tooling/native/ps5-pie-base.ld")
    for n in ("ps5-pie.ld", "app-symbols.map"):
        shutil.copy2(GL_SOURCE / "native-app" / n, OUT / "tooling/native" / n)

    param = json.loads((GL_SOURCE / "native-app/param.json").read_text())
    # The r2 title and the Chrono Trigger reference use the default page tables.
    param.pop("amm", None)
    param.pop("kernel", None)
    param["titleId"] = TITLE_ID
    param["conceptId"] = TITLE_ID[4:]
    param["contentId"] = f"UP9000-{TITLE_ID}_00-SILENTHILLPS5000"
    param["contentVersion"] = f"01.000.{REVISION:03d}"
    param["localizedParameters"]["en-US"]["titleName"] = f"{TITLE_NAME} (r{REVISION})"
    hfr_flags = 0x80040
    param["attribute3"] = (int(param.get("attribute3", 0)) & ~hfr_flags) | hfr_flags
    (OUT / "sce_sys/param.json").write_text(json.dumps(param, indent=2) + "\n")

    writer = OUT / "tooling/native/sce_module_writer.cpp"
    old = "write_u64(result.data, result.heap_size, std::numeric_limits<std::uint64_t>::max());"
    t = writer.read_text()
    assert t.count(old) == 1
    # The GOT can follow .data.rel.ro. Base the segment and its embedded
    # process parameters on the first byte of RELRO, as in the input ELF.
    got_base = "const std::uint64_t relro_file = got.file_offset;"
    relro_base = "const std::uint64_t relro_file = got.file_offset - (got.address - relro_start);"
    if t.count(got_base) == 1 and relro_base not in t:
        t = t.replace(got_base, relro_base)
    elif t.count(relro_base) != 1 or got_base in t:
        # Newer templates select the lowest RELRO section themselves.
        section_base = ("const Section &relro_source = relro_origin(image, relro_start);\n"
                        "    const std::uint64_t relro_file = relro_source.file_offset;")
        if t.count(section_base) != 1 or got_base in t:
            raise SystemExit(f"unrecognized RELRO layout in {writer}")
    # One GiB gives the static map set, 4K renderer, decompression buffers and
    # texture-pack cache room without advertising the whole title memory pool
    # as malloc heap.  GPU/direct-memory allocations are managed separately.
    writer.write_text(t.replace(old, "write_u64(result.data, result.heap_size, 0x40000000ULL);"))
    script = OUT / "tools/build.sh"
    t = script.read_text()
    for a, b in (('bash "$root/tools/setup-native-dependencies.sh" >/dev/null',
                  'test -x "$root/.deps/native/ps5-payload-sdk/bin/prospero-lld"'),
                 ('[[ -f $root/runtime/libc.prx ]] || bash "$root/tools/rebuild-libc.sh"',
                  'test -f "$root/runtime/libc.prx"'),
                 ("--eh-frame-hdr \\",
                  "--eh-frame-hdr --wrap=malloc --wrap=calloc --wrap=realloc --wrap=free "
                  "--wrap=posix_memalign --wrap=malloc_usable_size "
                  "--wrap=fopen --wrap=open --wrap=stat --wrap=lstat --wrap=access --wrap=opendir --wrap=readdir --wrap=closedir "
                  "--wrap=mkdir --wrap=remove --wrap=unlink --wrap=rmdir --wrap=rename --wrap=getcwd --wrap=abort --wrap=exit --wrap=_Exit \\")):
        assert t.count(a) == 1, a
        t = t.replace(a, b)
    script.write_text(t)

    env = os.environ.copy()
    env["PS5_PAYLOAD_SDK"] = str(sdk)
    for n in ("libSceAgc.so", "libSceAgcDriver.so"):
        shutil.copy2(GL_PREFIX / "lib" / n, sdk / "target/lib" / n)
    host_clang = os.environ.get("HOST_CLANG", "clang-18")
    rt = Path(run(host_clang, "--print-resource-dir", capture_output=True,
                  text=True).stdout.strip()) / "lib/linux/libclang_rt.builtins-x86_64.a"

    # Map overlays rely on being force-loaded, so their members go in as plain objects.
    extra = OUT / "vendor/objs"
    extra.mkdir()
    members = []
    for i, a in enumerate(archives):
        if a.name.startswith("libmap") or a.name == "libchara_global.a":
            d = extra / f"{i}_{a.stem}"
            d.mkdir()
            run("ar", "x", a.resolve(), cwd=d)
            members += sorted(d.glob("*.o*"))
    libs = list(objs) + members
    libs += [a for a in archives if not (a.name.startswith("libmap") or a.name in
             ("libchara_global.a", "libSDL2.a"))]
    sdl = Path(os.environ.get("SH_SDL_LIB", SDL_PREFIX / "lib/libSDL2.a"))
    gl_group = GL_PREFIX / "lib/libPS5OpenGLCore33.a"
    if not gl_group.is_file():
        gl_group = GL_PREFIX / "lib/libPS5OpenGL.a"
    libs += [sdl, gl_group]
    # Silent Hill and OpenAL Soft use the full libc++ locale/string runtime.
    # The clean-room libc.prx covers the app-facing C bridge; libc++'s locale
    # implementation additionally imports the console's LibcInternal ABI.
    libs += [sdk / f"target/lib/{n}" for n in
             ("libunwind.a", "libc++abi.a", "libc++.a", "libc.a",
              "libSceLibcInternal.so", "libSceAudioOut.so")] + [rt]
    for p in libs:
        if not Path(p).is_file():
            raise SystemExit(f"missing link input: {p}")
    group = (f'SEARCH_DIR("{sdk}/target/lib")\nSEARCH_DIR("{GL_PREFIX}/lib")\n'
             'EXTERN(ps5_agc_gate2_run)\nGROUP (\n' + "".join(f'  "{p}"\n' for p in libs) + ')\n')
    (OUT / "vendor/libsh.a").write_text(group)
    env["APP_STATIC_ARCHIVES"] = "vendor/libsh.a"
    for k in ("APP_ASSETS", "APP_DEFINITIONS", "APP_INCLUDE_PATHS", "PACBREW_PACKAGES", "PACBREW_INCLUDE_PATHS",
              "PACBREW_STATIC_ARCHIVES", "APP_RUNTIME_MODULES"):
        env[k] = ""
    run("bash", script, "Folder", env=env, cwd=OUT)
    boot_marker = f"Silent Hill r{REVISION}: main entered".encode()
    if boot_marker not in (OUT / "build/eboot.elf").read_bytes():
        raise SystemExit("The executable's boot marker does not match the package revision")
    app = OUT / "dist" / TITLE_ID
    write_symbols(OUT / "build/llvm-pie.elf", app / "trace.sym", build_id)
    run(sys.executable, HERE / "verify-load-layout.py", app / "eboot.bin")
    shutil.copytree(REPO / "pc_port/assets", app / "assets")
    listing = sorted(p.relative_to(app / "assets").as_posix() for p in (app / "assets").rglob("*") if p.is_file())
    (app / "assets/manifest.txt").write_text("\n".join(listing) + "\n")
    (app / "gamedata").mkdir()
    (app / "licenses").mkdir(exist_ok=True)
    shutil.copy2(REPO / "LICENSE", app / "licenses/Silent-Hill-Decomp-GPL-3.0.txt")
    shutil.copy2(REPO / "pc_port/PsyCross/LICENSE", app / "licenses/PsyCross-MIT.txt")
    copy_tree_if_present(GL_PREFIX / "share/licenses", app / "licenses/ps5-opengl")
    copy_tree_if_present(SDL_PREFIX / "share/licenses", app / "licenses/SDL2")
    copy_tree_if_present(PACBREW_PREFIX / "share/licenses", app / "licenses/PacBrew")
    build_commit = run("git", "-C", REPO, "rev-parse", "HEAD",
                       capture_output=True, text=True).stdout.strip()
    (app / "PS5_BUILD_INFO.txt").write_text(
        "Silent Hill Decomp - unofficial PS5 native port\n"
        f"source_commit={build_commit}\n"
        f"diagnostic_build={build_id}\n"
        f"content_version={param['contentVersion']}\n"
        f"profile={PROFILE}\n"
        f"default_display={DISPLAY_WIDTH}x{DISPLAY_HEIGHT}@{DISPLAY_FPS}\n"
        "display_selection=Options/Resolution; 1080p/1440p/2160p at 60/120; restart to apply\n"
        "display_config=/data/SilentHill/display.cfg (fallback /download0/display.cfg)\n"
        "renderer=PS5 OpenGL + SDL2\n"
        f"title_id={TITLE_ID}\n"
        "game_data=/data/SilentHill/gamedata or /app0/gamedata\n"
        "No copyrighted game data is included. Use files from a copy you own.\n"
    )
    profile_dist = REPO / "dist" / PROFILE
    final = profile_dist / TITLE_ID
    if final.exists():
        shutil.rmtree(final)
    final.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(app, final)
    # The boilerplate zips the folder before the assets are added, so the
    # archive is rebuilt from the finished folder.
    archive = profile_dist / f"SilentHill-PS5-{PROFILE}-{TITLE_ID}.zip"
    archive.unlink(missing_ok=True)
    run("python3", "-m", "zipfile", "-c", archive.name, TITLE_ID, cwd=profile_dist)
    print("folder:", final)
    print("archive:", archive)


if __name__ == "__main__":
    main()
