#!/bin/bash
# Build Incursion for macOS (arm64). Reproduces the first working POSIX build.
#
# Requires: Xcode command line tools, and SDL2 + pkg-config from Homebrew:
#     brew install sdl2 pkg-config
#
# Produces:  ./incursion         the game binary
#            ./mod/Incursion.Mod the compiled game data module
#
# Notes on the flags below -- each one exists for a specific reason:
#   -DDEBUG          builds the DEVELOPER binary: it carries the resource
#                    compiler, so it can turn lib/*.irh into mod/Incursion.Mod.
#                    See COMPILER below for why a shipped binary must not.
#   -Icompat         supplies <malloc.h>, which macOS does not have.
#   c++14 for two    src/Tokens.cpp and src/Art.cpp use the `register` keyword,
#   files            which C++17 removed. They are flex/ACCENT output.
#   gnu89 for *.c    src/cpp1-6.c are a K&R-era C preprocessor (DECUS cpp).
# INCURSION_FAST_PROBE names a file: log this entry point and stop (inc-rst61).
if [ -n "${INCURSION_FAST_PROBE:-}" ]; then
    echo "build" >> "$INCURSION_FAST_PROBE" || echo "INCURSION_FAST_PROBE: cannot append to $INCURSION_FAST_PROBE" >&2
    exit 3
fi

set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

# >>> play-build guard
# The bare epic worktree feeds Brian's play builds; a session builds in its own
# bead worktree instead (inc-i7fmc). Exit 4 is this guard's alone.
if [ "$(basename "$(pwd -P)")" = "Incursion-inc-pu6v" ] && [ "${INCURSION_PLAY_BUILD:-}" != 1 ]; then
    echo "build: REFUSED. This is the shared epic worktree that Brian's play builds come from (inc-i7fmc)." >&2
    echo "    A session MUST build in its own bead worktree: tools/worktree.sh <bead-id> inc-pu6v" >&2
    echo "    INCURSION_PLAY_BUILD=1 is only for a \"rebuild my bins\" request. Nothing was built." >&2
    exit 4
fi
# <<< play-build guard

# Refuse to compile a tree whose stored values or saved names collide (inc-cjos0
# phase 7e, F10: a hand merge of two branches runs no hook and no gate, so this is
# the one step every build passes). Exit 2 means "could not measure" (no master
# ref, no python3). Inside a git checkout, meaning the tree being built is itself
# a checkout (its git top level is $ROOT), exit 2 or a missing python3 STOPS the
# build, because a collision could go unseen (inc-cjos0 gap 13b). Outside git it
# warns and the build goes on: a source copy with no history, and a copy nested
# inside another checkout's logs/, which has no history of its own, count as
# outside git. A missing check file always warns, so an old ref still builds.
# Any other failure stops the build before a binary is written.
PRECHECK_START=$SECONDS
IN_GIT=0
if command -v git >/dev/null 2>&1; then
    GIT_TOP="$(git -C "$ROOT" rev-parse --show-toplevel 2>/dev/null || true)"
    if [ -n "$GIT_TOP" ] && [ "$(cd "$GIT_TOP" && pwd -P)" = "$(pwd -P)" ]; then
        IN_GIT=1
    fi
fi
for chk in tools/check_define_dups.py tools/check_stored_values.py tools/check_save_names.py; do
    if [ ! -f "$chk" ]; then
        echo "build: WARNING $chk not run (missing file); the build goes on"
        continue
    fi
    if ! command -v python3 >/dev/null 2>&1; then
        if [ "$IN_GIT" = 1 ]; then
            echo "build: STOPPED: python3 is missing, so $chk could not run and a collision could go unseen; no binary was built."
            echo "    Install python3."
            exit 1
        fi
        echo "build: WARNING $chk not run (missing python3); the build goes on"
        continue
    fi
    rc=0
    out="$(python3 "$chk" 2>&1)" || rc=$?
    if [ "$rc" = 2 ] && [ "$IN_GIT" = 1 ]; then
        echo "build: STOPPED by $chk (exit 2, could not measure); no binary was built:"
        printf '%s\n' "$out" | grep -v '^KNOWN' | tail -3 | sed 's/^/    /'
        echo "    The check could not measure, so a collision could go unseen."
        echo "    Make master resolvable (for example: git fetch origin master:master)."
        exit 1
    elif [ "$rc" = 2 ]; then
        echo "build: WARNING $chk could not measure (exit 2); the build goes on:"
        printf '%s\n' "$out" | grep -v '^KNOWN' | tail -3 | sed 's/^/    /'
    elif [ "$rc" != 0 ]; then
        echo "build: STOPPED by $chk (exit $rc); no binary was built:"
        printf '%s\n' "$out" | grep -v '^KNOWN' | tail -20 | sed 's/^/    /'
        exit 1
    fi
done
echo "build: stored values and saved names checked ($((SECONDS - PRECHECK_START))s)"

# A diagnostic build gets its own binary and its own object directory, so it
# never leaves half-instrumented objects behind for the next ordinary build:
#     EXTRA_CXXFLAGS=-DPATH_PROBE OUT=incursion-path ./build_macos.sh
#
# Pick a real probe as the example, not a broken one. This line used to name
# -DFLICKER_PROBE, which was the only probe the build script mentioned and was
# also the one instrument in the tree that could not see the defect it was
# built for. It is deleted now; see docs/DEVTOOLS-AUDIT.md.
# Which terminal backend to compile in. Only one can be linked at a time --
# each defines main(), Error() and Fatal().
#   libtcod  the SDL window build; the way to play.
#   posix    src/Wposix.cpp, which needs neither SDL nor libtcod and can run
#            with no display and no keyboard. See docs/HEADLESS-SPEC.md.
# Which host we are building on. macOS wants clang and an OpenGL framework;
# Linux wants gcc and neither. Both honour $CC/$CXX if the caller sets them.
HOST="$(uname -s)"
case "$HOST" in
    Darwin) CC="${CC:-clang}"; CXX="${CXX:-clang++}"; GUI_LIBS="-framework OpenGL"; DL_LIBS="" ;;
    # -ldl -lpthread: libtcod calls dlopen/dlclose and sem_*; src/DrawCensus.cpp
    # calls dladdr. macOS has all in libSystem; glibc before 2.34 keeps them in
    # separate libdl and libpthread. Harmless on newer glibc (stubs inside libc).
    Linux)  CC="${CC:-gcc}";   CXX="${CXX:-g++}";     GUI_LIBS="-ldl -lpthread"; DL_LIBS="-ldl" ;;
    *)      echo "Unsupported host '$HOST' (want Darwin or Linux)"; exit 1 ;;
esac
AR="${AR:-ar}"
NM="${NM:-nm}"

# Which machine the binary is FOR, as opposed to $HOST, the one it is built on.
#   native   (default) this host. Nothing changes.
#   windows  cross-compile Incursion.exe with mingw-w64. Install the toolchain
#            with `brew install mingw-w64`, and stage SDL2, zlib and their
#            headers under build/win-deps. The recipe is docs/WINDOWS-BUILD.md,
#            and staging is still a manual step: see inc-wefr.3.
# This is a separate axis from BACKEND on purpose. BACKEND picks which source
# file defines main(); TARGET picks which compiler and which libraries. Windows
# uses the SAME libtcod backend the Mac does.
TARGET="${TARGET:-native}"
WIN_DEPS="$ROOT/build/win-deps"
case "$TARGET" in
    native) ;;
    windows)
        # Not $CC/$CXX: those name a compiler for $HOST, and honouring them here
        # would silently build a Mac binary under a Windows name.
        CC="x86_64-w64-mingw32-gcc"; CXX="x86_64-w64-mingw32-g++"
        AR="x86_64-w64-mingw32-ar";  NM="x86_64-w64-mingw32-nm"
        GUI_LIBS=""
        OUT="${OUT:-Incursion.exe}"
        command -v "$CXX" >/dev/null 2>&1 \
            || { echo "No $CXX. Install it with: brew install mingw-w64"; exit 1; }
        [ -d "$WIN_DEPS/lib" ] \
            || { echo "No $WIN_DEPS/lib. Stage SDL2 and zlib for mingw first:"
                 echo "  see docs/WINDOWS-BUILD.md section 1."; exit 1; }
        ;;
    # TARGET is a common name to have exported already -- autotools, Rust and
    # several CI runners all set it. Say so, or a stray one in the environment
    # reads as this script being broken.
    *)      echo "Unknown TARGET '$TARGET' (want native or windows)."
            echo "If you did not set it, it came from the environment: unset TARGET."
            exit 1 ;;
esac

# -flifetime-dse=1 is load-bearing, not a tuning knob. Object::operator new
# (inc/Base.h:661) memsets every allocation to zero, and constructors across
# the Object/Thing/Creature/Item/Monster hierarchy lean on that fill instead
# of initialising their own members. C++ says an object's lifetime has not
# begun until its constructor runs, so at the default -flifetime-dse=2 GCC is
# entitled to DELETE that memset. Members nobody assigns then hold heap
# garbage, and a garbage hObj/handle is invalid moments after character
# creation (src/Registry.cpp:468, src/Registry.cpp:383).
#
# This is a class mask, so it applies to EVERY GCC build on EVERY host and
# target (Linux gcc and mingw alike), not only the Windows cross build it was
# first added for. GCC is detected by what the compiler IS -- it defines
# __GNUC__ without __clang__ -- not by its name, because `g++` on macOS is
# often clang and clang MUST NOT receive this flag.
#
# Measured 2026-09-07 in a Windows 11 ARM64 VM, same source, three binaries
# differing only in flags: -O2 crashes after chargen, -O0 is clean, and
# -O2 -flifetime-dse=1 is clean. Optimisation-dependent, so it is undefined
# behaviour the optimiser may exploit rather than a port defect.
#
# ponytail: this MASKS the defect, it does not remove it. The real fix is the
# constructor audit in inc-uusj -- every member initialised by its own
# constructor instead of by the allocator. clang has the same licence to
# elide that memset and merely does not take it today, so macOS is latent
# rather than safe. Do not read this flag as "a GCC problem".
#
# INCURSION_GCC_RAW_DSE=1 omits the flag. Regression guards that exist to SEE
# unassigned members (tools/check_gcc_o2_char_create.sh,
# tools/check_linux_save_roundtrip.sh --cc gcc) set it, because the mask would
# otherwise hide the very defect they are built to catch.
CXXFLAGS_EXTRA_GCC=""
if [ "${INCURSION_GCC_RAW_DSE:-0}" != 1 ] \
   && $CXX -dM -E -x c++ /dev/null 2>/dev/null | grep -q '__GNUC__' \
   && ! $CXX -dM -E -x c++ /dev/null 2>/dev/null | grep -q '__clang__'; then
    CXXFLAGS_EXTRA_GCC="-flifetime-dse=1"
fi

BACKEND="${BACKEND:-libtcod}"

case "$BACKEND" in
    libtcod) OUT="${OUT:-incursion}" ;;
    posix)   OUT="${OUT:-incursion-headless}" ;;
    *)       echo "Unknown BACKEND '$BACKEND' (want libtcod or posix)"; exit 1 ;;
esac

# src/Wposix.cpp needs alarm()/SIGALRM and fnmatch(), and mingw-w64 gates the
# first behind __USE_MINGW_ALARM and does not ship the second at all. The
# windowed build is scriptable on its own (-keys), so nothing is lost.
if [ "$TARGET" = windows ] && [ "$BACKEND" != libtcod ]; then
    echo "TARGET=windows builds the libtcod backend only (BACKEND=$BACKEND asked for)"
    exit 1
fi

# Is the resource compiler part of this binary?
#
#   COMPILER=yes  (default)  the developer build. It can run -compile main.irc
#                            to produce mod/Incursion.Mod, and it is what every
#                            tool in tools/ expects.
#   COMPILER=no              a SHIPPABLE build. No compiler, no parser, no
#                            preprocessor.
#
# THIS IS NOT A SIZE OPTIMISATION. src/Art.cpp is the ACCENT parser runtime, and
# its own header says, at src/Art.cpp:2-7, that it is GPLv2 and "cannot be
# compiled into any distributed binaries, otherwise it will be a GPL violation".
# Every macOS binary built before 2026-08-16 contained it, because -DDEBUG was
# unconditional here. See inc-9df.5.
#
# WHY WHOLE FILES ARE EXCLUDED RATHER THAN LEFT TO #ifdef. src/RComp.cpp and
# src/Art.cpp are each wrapped in one #ifdef DEBUG and would compile to nothing
# anyway -- but src/yygram.cpp and src/Tokens.cpp are NOT wrapped, and they call
# AllocString() and AllocRegister() -- called at src/yygram.cpp:7857 and
# src/yygram.cpp:8548, defined inside the block that just vanished. That
# undefined-symbol link failure is the whole reason -DDEBUG was pinned on here
# in the first place. Windows solved it the same way: build.bat:93 filters
# yygram.cpp, tokens.cpp and cpp*.c out of a Release build.
#
# WHAT ELSE DROPPING -DDEBUG CHANGES, and all three are what a shipped game
# should do:
#   src/Player.cpp:791    wizard mode starts honouring the OPT_DISALLOW game
#                         option instead of ignoring it
#   src/Main.cpp:2181     the "(Debugging Commands)" entry leaves the start menu
#   src/Wlibtcod.cpp:632  Breakpad crash reporting is enabled -- Windows only,
#                         since USE_BREAKPAD is not defined here
COMPILER="${COMPILER:-yes}"
case "$COMPILER" in
    yes|no) ;;
    *) echo "Unknown COMPILER '$COMPILER' (want yes or no)"; exit 1 ;;
esac
EXTRA_CXXFLAGS="${EXTRA_CXXFLAGS:-}"
# Some diagnostics have to reach the linker as well as the compiler --
# AddressSanitizer is the one that made this necessary:
#   EXTRA_CXXFLAGS="-fsanitize=address -g" EXTRA_LDFLAGS=-fsanitize=address \
#   BACKEND=posix OUT=incursion-asan ./build_macos.sh
# UndefinedBehaviorSanitizer takes the same two. tools/check_load_corrupt.sh
# prefers this binary, and refuses it when a file in src/ or inc/ is newer:
#   EXTRA_CXXFLAGS="-fsanitize=undefined -g" EXTRA_LDFLAGS=-fsanitize=undefined \
#   BACKEND=posix OUT=incursion-ubsan ./build_macos.sh
EXTRA_LDFLAGS="${EXTRA_LDFLAGS:-}"

# The C++ warning switch. It defaults to -w, which is what every ordinary build
# has always used, so leaving this unset changes nothing.
#
# IT EXISTS BECAUSE EXTRA_CXXFLAGS CANNOT TURN A WARNING BACK ON. clang's -w is
# not an ordinary -W option that a later one overrides: it sets
# SuppressAllDiagnostics on the diagnostic engine, and nothing after it revives
# a warning. Verified on clang 17, arm64: -w -Wno-everything -Wformat and even
# -w -Werror=format both print nothing on a call with too few arguments, while
# the same command without -w reports it. So a diagnostic build must REPLACE
# -w, not append to it:
#   WARN_FLAGS="-Wno-everything -Wformat" EXTRA_CXXFLAGS=-DFMTAUDIT \
#   OUT=incursion-fmt BACKEND=posix ./build_macos.sh
# Set EXTRA_CXXFLAGS to something as well, as above, so the build takes the
# instrumented path: its own object directory, and no rewrite of the shared
# mod/Incursion.Mod. See tools/check_format_strings.sh.
WARN_FLAGS="${WARN_FLAGS:--w}"

# The object directory must encode every flag that changes what an object IS.
# COMPILER belongs in it: a shipping build and a developer build differ by
# -DDEBUG, and -DDEBUG changes real code in Player.cpp and Main.cpp, so sharing
# a directory would link a mixture of the two and the result would be neither.
if [ "$TARGET" != native ]; then
    # A cross build's objects are for another machine entirely, so they get a
    # directory of their own no matter what OUT says.
    OBJ="$ROOT/build/obj-$TARGET-$OUT"
    [ "$COMPILER" = no ] && OBJ="$OBJ-nocompiler"
elif [ "$OUT" = "incursion" ] && [ -z "$EXTRA_CXXFLAGS" ] && [ "$COMPILER" = yes ]; then
    OBJ="$ROOT/build/obj"
elif [ "$COMPILER" = no ]; then
    OBJ="$ROOT/build/obj-$OUT-nocompiler"
else
    OBJ="$ROOT/build/obj-$OUT"
fi
# inc-kx693: every damage type needs exactly one row in the DTypeHP table.
python3 "$ROOT/tools/check_dtype_hp_table.py" \
    || { echo "BUILD STOPPED: fix the DTypeHP table in src/Tables.cpp (tools/check_dtype_hp_table.py)."; exit 1; }
# inc-rddai: every item quality name needs exactly one row in the QualityTable.
python3 "$ROOT/tools/check_quality_table.py" \
    || { echo "BUILD STOPPED: fix the QualityTable in src/Tables.cpp (tools/check_quality_table.py)."; exit 1; }
mkdir -p "$OBJ" "$ROOT/mod" "$ROOT/logs" "$ROOT/save"

if [ "$COMPILER" = yes ]; then
    DEBUG_DEFINE="-DDEBUG"
    # The compiler, the parser it generates, and the preprocessor it feeds.
    SKIP_SOURCES=""
else
    DEBUG_DEFINE=""
    SKIP_SOURCES="RComp Art yygram Tokens"
fi

if [ "$TARGET" = windows ]; then
    # SDL2 and zlib come from build/win-deps, not from pkg-config: pkg-config on
    # this Mac answers for the Mac. -lmingw32 -lSDL2main is what gives the .exe a
    # WinMain, and -mwindows puts it in the GUI subsystem so no console opens
    # behind the game window. libSDL2.dll.a is named by PATH, not by -lSDL2, for
    # the reason LINK_LIBS gives below.
    #
    # -DTCODLIB_API= is not optional. libtcod/include/libtcod.h:152-163 makes
    # TCODLIB_API mean __declspec(dllimport) on Windows, so every call into the
    # vendored static library looks for an __imp_ symbol that a static archive
    # does not have. The macro is #ifndef-guarded, so defining it empty on both
    # sides of the link -- here and in TFLAGS below -- turns those back into
    # ordinary calls. Mac and Linux never see this: there TCODLIB_API is empty.
    SDL_CFLAGS="-I$WIN_DEPS/include -I$WIN_DEPS/include/SDL2"
    SDL_LIBS="-L$WIN_DEPS/lib -lmingw32 -lSDL2main $WIN_DEPS/lib/libSDL2.dll.a"
    INCLUDES="-Iinc -Ilib -Ilibtcod/include -Icompat $SDL_CFLAGS"
    DEFINES="$DEBUG_DEFINE -DLIBTCOD_TERM -DTCODLIB_API="
    SKIP_BACKENDS="Wcurses Wposix"
    # -static is what keeps the package to ONE DLL. Without it the .exe also
    # imports libgcc_s_seh-1.dll, libstdc++-6.dll and libwinpthread-1.dll, none
    # of which ships with any Windows, so a player who has not installed mingw
    # gets "the code execution cannot proceed" and nothing else. Measured with
    # objdump -p: 3 extra DLLs without it, 0 with it.
    #
    # -static-libgcc -static-libstdc++ do NOT do the job on their own. The GCC
    # driver expands each to -Bstatic <lib> -Bdynamic, so its own -Bdynamic
    # lands after libstdc++, and libstdc++'s gthread layer (pthread_once,
    # pthread_key_create, pthread_mutex_*) then resolves against the DLL.
    #
    # SDL2 escapes -static because SDL_LIBS names libSDL2.dll.a by path rather
    # than with -lSDL2. -static changes the -l search, and a path is not a
    # search, so this one library still links as a DLL import.
    LINK_LIBS="-L$WIN_DEPS/lib -lz -mwindows -static"
elif [ "$BACKEND" = posix ]; then
    SDL_CFLAGS=""
    SDL_LIBS=""
    INCLUDES="-Iinc -Ilib -Icompat"
    DEFINES="$DEBUG_DEFINE -DPOSIX_TERM"
    SKIP_BACKENDS="Wlibtcod Wcurses"
    # ncurses ships with macOS and with every Linux distribution, so this adds
    # no dependency to install. It is used only to draw to a real terminal;
    # a headless run never calls into it.
    LINK_LIBS="-lz -lncurses $DL_LIBS"
else
    SDL_CFLAGS="$(pkg-config --cflags sdl2)"
    SDL_LIBS="$(pkg-config --libs sdl2)"
    INCLUDES="-Iinc -Ilib -Ilibtcod/include -Icompat $SDL_CFLAGS"
    DEFINES="$DEBUG_DEFINE -DLIBTCOD_TERM"
    SKIP_BACKENDS="Wcurses Wposix"
    LINK_LIBS="-lz $GUI_LIBS"
fi

# ------------------------------------------------------- parallel compile ---
# pjob <label> <command...> runs one compile in the background, at most
# INCURSION_BUILD_JOBS at once (default: the core count). Each compile's output
# goes to its own log and is printed as one block when the compile ends; a
# failed compile prints its log under "FAILED:" and pjob_wait then stops the
# build. No object is skipped or reordered: only the wall time changes.
BUILD_JOBS="${INCURSION_BUILD_JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)}"
case "$BUILD_JOBS" in ''|*[!0-9]*|0) BUILD_JOBS=1 ;; esac
PJOB_DIR="$(mktemp -d "${TMPDIR:-/tmp}/incursion-build.XXXXXX")"
trap 'rm -rf "$PJOB_DIR"' EXIT
pjob() {
    local label="$1"; shift
    while [ "$(jobs -r | wc -l)" -ge "$BUILD_JOBS" ]; do sleep 0.05; done
    (
        log="$PJOB_DIR/$(printf '%s' "$label" | tr '/' '_').log"
        if "$@" > "$log" 2>&1; then
            [ -s "$log" ] && cat "$log"
            exit 0
        fi
        { echo "FAILED: $label"; cat "$log"; } >&2
        : > "$log.failed"
        exit 1
    ) &
}
pjob_wait() {
    wait || true
    if ls "$PJOB_DIR"/*.failed > /dev/null 2>&1; then
        echo "build: STOPPED, a compile failed ($(ls "$PJOB_DIR"/*.failed | wc -l | tr -d ' ') file(s)); no binary was built" >&2
        exit 1
    fi
}

# ---------------------------------------------------------------- libtcod ----
# Built from the vendored copy. The bundled zlib is too old to compile against
# a modern SDK (it redefines fdopen), so it is skipped in favour of system -lz.
TCODLIB="$ROOT/build/libtcod_local.a"
TOBJ="$ROOT/build/tcodobj"
TCOD_PIC="-fPIC"
TCOD_CSTD=""
TCOD_API=""
if [ "$TARGET" = windows ]; then
    TCODLIB="$ROOT/build/libtcod_win.a"
    TOBJ="$ROOT/build/tcodobj-win"
    # Same reason as DEFINES above: without it libtcod's own cross-file calls
    # also go looking for __imp_ symbols.
    TCOD_API="-DTCODLIB_API="
    # All PE code is position independent, so -fPIC only earns a warning per file.
    TCOD_PIC=""
    # libtcod/include/libtcod.h:143 is `typedef uint8 bool;`. GCC 15 and later
    # default to C23, where bool is a keyword and that line is an error. Apple
    # clang still defaults to gnu17 and never sees it, so only this arm pins it.
    TCOD_CSTD="-std=gnu17"
fi
if [ "$BACKEND" = posix ]; then
    TCODLIB=""
elif [ ! -f "$TCODLIB" ]; then
    echo "--- building vendored libtcod ---"
    mkdir -p "$TOBJ"
    TFLAGS="-O2 -w $TCOD_PIC $TCOD_API -DTCOD_SDL2 -DNO_OPENGL $SDL_CFLAGS -Ilibtcod/include -Ilibtcod/src"
    for f in $(find libtcod/src -name '*.c' -o -name '*.cpp'); do
        case "$f" in libtcod/src/zlib/*) continue ;; esac
        o="$TOBJ/$(echo "$f" | tr '/' '_').o"
        if [ "${f##*.}" = "c" ]; then
            pjob "$f" $CC $TCOD_CSTD $TFLAGS -c "$f" -o "$o"
        else
            pjob "$f" $CXX $TFLAGS -fpermissive -c "$f" -o "$o"
        fi
    done
    pjob_wait
    $AR rcs "$TCODLIB" "$TOBJ"/*.o
fi

# ------------------------------------------------------------------ game -----
echo "--- compiling Incursion ---"
# $CXXFLAGS_EXTRA_GCC carries -flifetime-dse=1 for a GCC compiler on any host
# or target; it is empty for clang and when INCURSION_GCC_RAW_DSE=1. It and
# $CXXFLAGS_EXTRA_TARGET sit BEFORE $EXTRA_CXXFLAGS so a caller can still
# override them from the command line.
CXXFLAGS="-O2 $WARN_FLAGS -fpermissive -Wno-narrowing ${CXXFLAGS_EXTRA_TARGET:-} ${CXXFLAGS_EXTRA_GCC:-} $DEFINES $INCLUDES $EXTRA_CXXFLAGS"
CFLAGS="-O2 -w -Wno-implicit-function-declaration -Wno-implicit-int -Wno-return-mismatch -Wno-return-type $DEBUG_DEFINE -Iinc -Ilib -Icompat"

# Record sizes and pad tables for the save coverage check come from the
# compiler, with THESE flags, on every build (inc-cjos0 phase 8a): a hand-written
# number is a merge conflict nobody can resolve by hand. The header lives beside
# this build's objects' name, so two builds with different flags never share one.
# The generator exits 1 and names the class when it cannot measure one; it writes
# "LAYOUT_MEASURED 0" for a compiler with no layout dump (gcc, mingw) and then the
# coverage check reports "not measured" rather than passing. INCURSION_LAYOUT_
# UNMEASURED=1 forces that path.
GEN="$ROOT/build/gen/$(basename "$OBJ")"
mkdir -p "$GEN"
if command -v python3 >/dev/null 2>&1 && [ -f tools/gen_record_layout.py ]; then
    GEN_START=$SECONDS
    if ! python3 -B tools/gen_record_layout.py --cxx "$CXX" --out "$GEN/RecordLayout.h" -- $CXXFLAGS; then
        echo "build: STOPPED by tools/gen_record_layout.py; no binary was built"
        exit 1
    fi
    echo "build: record layout generated ($((SECONDS - GEN_START))s)"
else
    echo "build: WARNING no python3 or tools/gen_record_layout.py; record layout not measured"
    rm -f "$GEN/RecordLayout.h"
fi
# The value -> name tables the field-value observer prints beside a typed number, from the family marks of
# inc/Defines.h (inc-cjos0 phase 8, D3). Never a hand table. Without python3 the observer prints bare numbers.
if command -v python3 >/dev/null 2>&1 && [ -f tools/gen_family_names.py ]; then
    if ! python3 -B tools/gen_family_names.py --out "$GEN/FamilyNames.h"; then
        echo "build: STOPPED by tools/gen_family_names.py; no binary was built"
        exit 1
    fi
else
    rm -f "$GEN/FamilyNames.h"
fi
CXXFLAGS="$CXXFLAGS -I$GEN"

# INCURSION_MODULE_ONLY=1 (set by tools/pressure/oracle.sh only): $ROOT/$OUT is already a binary built from
# byte-identical C++ sources (inc-cjos0 phase 8, D5). Skip the compile and the link. The data step below still
# recompiles mod/Incursion.Mod from lib/ and runs the order guard and the schema coverage check, as a full build does.
if [ "${INCURSION_MODULE_ONLY:-}" = 1 ] && [ -x "$ROOT/$OUT" ]; then
echo "build: module only; reusing $OUT (INCURSION_MODULE_ONLY=1)"
else
for f in src/*.cpp; do
    n="$(basename "$f" .cpp)"
    # Only one backend links: each defines main(), Error() and Fatal().
    skip=
    for b in $SKIP_BACKENDS; do [ "$n" = "$b" ] && skip=1; done
    # And, in a shipping build, the resource compiler and everything it drags in.
    for b in $SKIP_SOURCES; do [ "$n" = "$b" ] && skip=1; done
    [ -n "$skip" ] && continue
    std="c++17"
    case "$n" in Tokens|Art) std="c++14" ;; esac
    pjob "$f" $CXX -std=$std $CXXFLAGS -c "$f" -o "$OBJ/$n.o"
done

# src/cpp1-6.c are the DECUS preprocessor, used only by -compile, so a shipping
# binary leaves them out. src/lz.c and src/rle.c must NOT go with them: they are
# the compression Registry uses to read a save or a module at run time
# (src/Term.cpp, CFile::LoadCompressed), and dropping them fails the link with
# four undefined symbols that look like compiler leftovers and are not.
for f in src/*.c; do
    n="$(basename "$f" .c)"
    if [ "$COMPILER" = no ]; then
        case "$n" in cpp[1-6]) continue ;; esac
    fi
    pjob "$f" $CC -std=gnu89 $CFLAGS -c "$f" -o "$OBJ/c_$n.o"
done
pjob_wait

echo "--- linking ---"
$CXX -std=c++17 $EXTRA_LDFLAGS -o "$ROOT/$OUT" "$OBJ"/*.o $TCODLIB $SDL_LIBS $LINK_LIBS
fi

# ------------------------------------------------------------- game data -----
# A shipping binary cannot build its own data: that is the point of it. The
# module has to come from a developer build of the SAME source, because
# Registry writes raw struct bytes and the file is welded to the layout of the
# binary that produced it.
# NOTHING DETECTS A MODULE THAT HAS FALLEN BEHIND ITS SCRIPTS. Registry stamps
# every file with a layout digest (src/Registry.cpp:61) and refuses a mismatch,
# so a module built by a DIFFERENT struct layout is caught. A module with the
# right layout and last week's rules is not: it loads in silence. Gating the
# compile on the file being ABSENT therefore let a script-only fix build clean
# and change nothing in the game -- twice on 2026-08-22, once nearly reported
# as a fix. See inc-nx6c.
#
# So an ordinary developer build recompiles it every time. Five seconds is
# cheaper than one fix that fixed nothing, and it needs no freshness test to be
# right: it also covers the case that a date stamp or a hash of the scripts
# would BOTH miss, which is a change to the resource compiler itself building a
# different module out of identical scripts.
#
# Instrumented builds (EXTRA_CXXFLAGS set) keep the old absence-gate on
# purpose. They share this one module file with the ordinary build, so a flag
# that moved a struct would leave behind a module the ordinary binary then
# refuses to load.
#
# A CROSS BUILD CANNOT DO ANY OF THIS. Its binary does not run on this machine,
# so it takes the module a NATIVE developer build of the same source wrote. That
# is safe for the reason docs/SAVE-SCHEMA-SPEC.md gives: the module is
# fixed-width and layout-safe, and src/AbiCheck.cpp's static_asserts fail the
# compile above if any of those widths differ on the target.
if [ "$TARGET" != native ]; then
    if [ ! -f "$ROOT/mod/Incursion.Mod" ]; then
        echo
        echo "No mod/Incursion.Mod, and a $TARGET binary cannot compile one here."
        echo "Build the native developer binary first, which will produce it:"
        echo "    ./build_macos.sh"
        exit 1
    fi
elif [ ! -f "$ROOT/mod/Incursion.Mod" ] || { [ -z "$EXTRA_CXXFLAGS" ] && [ "$COMPILER" = yes ]; }; then
    if [ "$COMPILER" = no ]; then
        echo
        echo "No mod/Incursion.Mod, and this build has no resource compiler."
        echo "Build the developer binary first, which will produce it:"
        echo "    ./build_macos.sh"
        exit 1
    fi
    echo "--- compiling game data module (this takes ~5s) ---"
    "$ROOT/$OUT" -compile main.irc
    # inc-4320: the save format is append-only, so a misplaced resource or
    # script variable must fail the build minutes after the edit, not at the
    # landing gate. This build just compiled the module, so run the order guard
    # on it and fail closed.
    # inc-ep4y: guard with the binary that just wrote the module, not a stray
    # incursion-headless (unbuilt here).
    INCURSION_ORDER_BIN="$ROOT/$OUT" "$ROOT/tools/order_guard.sh" || exit 1
    # inc-mhn1w: only tools/finish_bead.sh writes tools/resource_order.ledger, so
    # an ordinary build leaves it untouched. finish_bead.sh sets
    # INCURSION_RECORD_LEDGER=1: on a green plain check it demands the ledger
    # records the module and re-records a legal append. A break keeps the ledger
    # untouched: only a green plain check reaches --record.
    if [ "${INCURSION_RECORD_LEDGER:-}" = "1" ] \
       && INCURSION_ORDER_BIN="$ROOT/$OUT" python3 "$ROOT/tools/resource_order_check.py"; then
        if ! INCURSION_ORDER_BIN="$ROOT/$OUT" python3 "$ROOT/tools/resource_order_check.py" --require-recorded; then
            INCURSION_ORDER_BIN="$ROOT/$OUT" python3 "$ROOT/tools/resource_order_check.py" --record || exit 1
            echo "order ledger: recorded the module's new entries."
        fi
    fi
fi

# The schema coverage check, early: a member added to an archived class with no
# FIELD_ line used to stop the build at a hand-written static_assert. The pads
# are generated now, so the only thing that notices is the coverage check, and
# this runs it. It needs the module compiled just above and a binary that runs
# here, so only the ordinary headless developer build does it. The posix build
# defines DEBUG (COMPILER=yes), which is what makes coverage run. A finding stops
# the build; the lines name the class (Player or Monster, the objects written)
# and the uncovered offset and length.
if [ "$BACKEND" = posix ] && [ "$TARGET" = native ] && [ "$COMPILER" = yes ] \
   && [ -z "$EXTRA_CXXFLAGS" ]; then
    COV_START=$SECONDS
    COVDIR="$(mktemp -d "${TMPDIR:-/tmp}/incursion-cov.XXXXXX")"
    "$ROOT/$OUT" -schematest "$COVDIR" -timeout 120 < /dev/null > "$COVDIR/out.txt" 2>&1 || true
    if grep -q "SCHEMA COVERAGE" "$COVDIR/out.txt"; then
        echo "build: STOPPED by the schema coverage check; a saved class has bytes no FIELD_ line covers:"
        grep "SCHEMA COVERAGE" "$COVDIR/out.txt" | sort -u | head -20 | sed 's/^/    /'
        echo "    add the FIELD_ line (or FIELD_SKIP for a member that is deliberately not saved)"
        rm -rf "$COVDIR"
        exit 1
    fi
    { grep "^coverage: " "$COVDIR/out.txt" || true; } | sort -u
    rm -rf "$COVDIR"
    echo "build: schema coverage checked ($((SECONDS - COV_START))s)"
fi

echo
echo "Built: $ROOT/$OUT"
echo "Data:  $ROOT/mod/Incursion.Mod"
if [ "$COMPILER" = no ]; then
    echo
    echo "This is a SHIPPING build: no resource compiler, no GPLv2 ACCENT"
    echo "runtime, and -compile will not work. Confirm with:"
    echo "    $NM '$ROOT/$OUT' | grep -c 'yyparse\|yyselect\|yymallocerror'"
    echo "expecting 0. Those three are every function src/Art.cpp defines, and"
    echo "Art.cpp is the GPLv2 file. Do not grep for 'accent' -- none of the"
    echo "symbols carry that word, so it reports 0 either way."
fi
