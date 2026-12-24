#!/usr/bin/env python3
"""Adds the 3DS host to a checkout of metroid-zm-recomp or metroid-fs-recomp.

Usage: apply.py CHECKOUT   (run once on a clean checkout)
"""
import re, shutil, sys
from pathlib import Path

root = Path(sys.argv[1]).resolve()
here = Path(__file__).resolve().parent
g = "MF" if (root / "mf_us.sha1").exists() else "MZM"
l = g.lower()

def edit(rel, *subs):
    p = root / rel
    s = p.read_text()
    for old, new in subs:
        if s.count(old) != 1:
            sys.exit(f"{rel}: expected exactly one match for: {old[:70]!r}, found {s.count(old)}")
        s = s.replace(old, new)
    p.write_text(s)

shutil.copytree(here / "platform/3ds", root / "platform/3ds", dirs_exist_ok=True)

edit("CMakeLists.txt",
     ("set(CMAKE_POSITION_INDEPENDENT_CODE ON)", "if(NOT NINTENDO_3DS)\n  set(CMAKE_POSITION_INDEPENDENT_CODE ON)\nendif()"),
     ("if(NOT ANDROID)\n    find_package(OpenMP", "if(NOT ANDROID AND NOT NINTENDO_3DS)\n    find_package(OpenMP"),
     (f'elseif({g}_HOST STREQUAL "sdl")', f'elseif({g}_HOST STREQUAL "3ds")\n    include(platform/3ds/host.cmake)\nelseif({g}_HOST STREQUAL "sdl")'))

edit("port/include/port.h",
     ("#define PORT_AUDIO_RATE 48000", "#ifdef __3DS__\n#define PORT_AUDIO_RATE 32000 // the DSP resamples; fewer samples to mix\n#else\n#define PORT_AUDIO_RATE 48000\n#endif"))

edit("port/src/main.c",
     ("#include <setjmp.h>", '#ifdef __3DS__\n#include "../../platform/3ds/host_3ds.h"\n#endif\n#include <setjmp.h>'),
     (f'    __android_log_vprint(ANDROID_LOG_INFO, "{l}", fmt, ap);\n#else',
      f'    __android_log_vprint(ANDROID_LOG_INFO, "{l}", fmt, ap);\n#elif defined(__3DS__)\n    Host3ds_LogV(fmt, ap);\n#else'),
     (f'    __android_log_vprint(ANDROID_LOG_FATAL, "{l}", fmt, ap);\n#else',
      f'    __android_log_vprint(ANDROID_LOG_FATAL, "{l}", fmt, ap);\n#elif defined(__3DS__)\n    static char text[256];\n    vsnprintf(text, sizeof(text), fmt, ap);\n    Port_Log("FATAL: %s", text);\n    Host3ds_Fatal(text);\n#else'))

# The ROM copy lives at a fixed address, so save states can hold pointers to it.
edit("port/src/assets.c",
     ("static uint8_t* sRom;", "#ifdef __3DS__\nstatic uint8_t sRomFixed[8 * 1024 * 1024] __attribute__((aligned(16)));\n#endif\nstatic uint8_t* sRom;"),
     ("    free(sRom);\n    sRom = malloc(size);", "#ifdef __3DS__\n    sRom = size <= sizeof(sRomFixed) ? sRomFixed : NULL;\n#else\n    free(sRom);\n    sRom = malloc(size);\n#endif"))

s = (root / "port/src/savestate.c").read_text()
s = s.replace("#include <link.h>\n", "#ifndef __3DS__\n#include <link.h>\n#endif\n")
a = s.index("static int FindModule(")
b = s.index("static ModuleRange Module(void)")
s = s[:a] + "#ifdef __3DS__\n// Fixed addresses, from the linker script.\nextern unsigned char __start__[], __end__[];\nstatic ModuleRange Module(void)\n{\n    return (ModuleRange){ 0, (uintptr_t)__start__, (uintptr_t)__end__ };\n}\n#else\n" + s[a:]
e = s.index("\n}\n", s.index("static ModuleRange Module(void)\n{\n    static")) + 3
s = s[:e] + "#endif\n" + s[e:]
old = "saved.codeOffset != now.codeOffset || saved.romSize != now.romSize)"
assert s.count(old) == 1
s = s.replace(old, "saved.codeOffset != now.codeOffset || saved.romSize != now.romSize\n#ifdef __3DS__\n        || saved.moduleBase != now.moduleBase || saved.romBase != now.romBase // nothing is relocated\n#endif\n    )")
(root / "port/src/savestate.c").write_text(s)

# PPU: the per-line loop becomes a function that a host can share between cores.
p = root / "port/ppu/src/mode1.c"
s = p.read_text()
head = "#pragma omp parallel for schedule(static)\n    for (line = 0; line < MODE1_GBA_HEIGHT; ++line) {\n"
assert s.count(head) == 1
i = s.index(head)
body_start = i + len(head)
body_end = s.index("\n    }\n}\n", body_start)
body = s[body_start:body_end]
fn = s.index("void virtuappu_mode1_render_frame(const PPUMemory* ppu) {")
line_fn = '''/* Everything one scanline needs; the lines are independent of each other. */
typedef struct Mode1LineContext {
    bool affine;
    bool per_line_io;
    uint16_t dispcnt;
    int frame_width;
    const uint16_t* per_line_dispcnt;
    const uint8_t (*io_snapshots)[MODE1_IO_MEM_SIZE];
    const int32_t* aff_ref_x;
    const int32_t* aff_ref_y;
} Mode1LineContext;

static void mode1_render_one_line(void* arg, int line) {
    const Mode1LineContext* ctx = arg;
    const bool affine = ctx->affine;
    const bool per_line_io = ctx->per_line_io;
    const uint16_t dispcnt = ctx->dispcnt;
    const int frame_width = ctx->frame_width;
    const uint16_t* per_line_dispcnt = ctx->per_line_dispcnt;
    const uint8_t (*io_snapshots)[MODE1_IO_MEM_SIZE] = ctx->io_snapshots;
    const int32_t* aff_ref_x = ctx->aff_ref_x;
    const int32_t* aff_ref_y = ctx->aff_ref_y;
''' + re.sub(r"(?m)^    ", "", body) + "\n}\n\n#ifdef __3DS__\n#include \"../../../platform/3ds/host_3ds.h\"\n#endif\n\n"
call = '''    Mode1LineContext ctx = { affine, per_line_io, dispcnt, frame_width, per_line_dispcnt,
                             (const uint8_t (*)[MODE1_IO_MEM_SIZE])io_snapshots, aff_ref_x, aff_ref_y };
#ifdef __3DS__
    /* The register events of the frame have run: when it is late, only the
     * drawing is left out. */
    if (!Port_PpuSkipFrame())
        Port_PpuParallel(mode1_render_one_line, &ctx, MODE1_GBA_HEIGHT);
#else
#pragma omp parallel for schedule(static)
    for (line = 0; line < MODE1_GBA_HEIGHT; ++line) {
        mode1_render_one_line(&ctx, line);
    }
#endif
}
'''
s = s[:fn] + line_fn + s[fn:i] + call + s[body_end + len("\n    }\n}\n"):]
p.write_text(s)
# Fusion's table of RAM addresses is written for 64-bit pointers.
if g == "MF":
    for rel in ("port/game/ram_symbols.c", "tools/port/gen_ram_symbols.py"):
        p = root / rel
        s = p.read_text()
        assert ".quad" in s
        s = s.replace(".quad", ".long")
        p.write_text(s)
print("ok", g)
