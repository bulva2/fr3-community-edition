"""Build the Linux version, buildlinux/fr3_de, on Windows with Clang (the "ziglang" package, which has Linux's headers and linker).
The libraries are made by tools/linux_libraries.sh.
The sources are the 64-bit version's (build64.py) with two more changes: Linux's long has 8 bytes and its wchar_t 4, the game's data has 4 and 2.
Usage: python tools/buildlinux.py   (all messages: buildlinux/log.txt)
The result is the folder buildlinux/fr3_de-linux; the game's files still have to be copied into it."""
import collections, inspect, pathlib, re, shutil, subprocess, sys
import build, build64, x64ptr, x64shaders

OUT = build.ROOT / 'buildlinux'
FOLDER = OUT / 'fr3_de-linux'
MODS = build.ROOT / 'src' / 'linux'
ZIG = build.ROOT / '3rdparty/zig/ziglang/zig.exe'
SDL = build.ROOT / '3rdparty/linux/SDL3-3.4.22'
LIBRARIES = build.ROOT / '3rdparty/linux/lib'        # libSDL3.so.0 and libvulkan.so.1
FFMPEG = build.ROOT / '3rdparty/linux/ffmpeg'        # only the decoders of the music and the films, linked into the game
TARGET = ['-target', 'x86_64-linux-gnu.2.31', '-O2', '-g', '-fno-pie', '-fno-sanitize=all', '-ffunction-sections', '-w']
FLAGS = [*TARGET, '-S', '-emit-llvm', '-std=gnu17', '-fms-extensions', '-fpermissive', '-funsigned-char', '-fshort-wchar', '-fno-builtin-wcslen',
         '-fno-strict-aliasing', '-fwrapv', '-ffp-contract=off', '-D_WIN64',
         *(f'-Wno-{w}' for w in ('int-conversion', 'incompatible-pointer-types', 'incompatible-function-pointer-types', 'implicit-function-declaration', 'implicit-int', 'return-type')),
         '-include', 'malloc.h', '-include', 'x64.h', '-include', 'linux.h']
# the renderer has no 4-byte pointers; Direct3D's headers are those of the Windows compiler in the same package
RENDERER = [*TARGET, '-c', '-std=gnu17', '-fms-extensions', f'-I{MODS / "native"}', f'-I{x64shaders.SDK / "Include"}', f'-I{build64.SHADERS.parent}',
            '-idirafter', ZIG.parent / 'lib/libc/include/any-windows-any']
REPLACED = ['getdxver.c', 'a_stream.c', 'wma.c']        # by platform.c and sound.c of src/linux


# What Clang refuses and the other compilers accept.
CHANGES = [
    ('PHYSICS_DATA physics_input_data[MAX_RIGID_BODIES];', 'PHYSICS_DATA physics_input_data[MAX_RIGID_BODIES];'
     ' asm(".globl physics_input_data_x64\\n.set physics_input_data_x64, physics_input_data");'),        # its name in two other files
    ('get_free_entity(void)', 'get_free_entity()'), ('get_free_entity(int type)', 'get_free_entity()'),        # declared in two ways
    ('va_arg(*args,', 'va_arg(*(va_list *)args,'), ('va_arg(*pargs,', 'va_arg(*(va_list *)pargs,'),
    ('L"SOURCE", &movie_source_filter)', 'L"SOURCE", (void *)&movie_source_filter)'), ('->EnumMediaTypes(pin, &types)', '->EnumMediaTypes(pin, (void *)&types)'),
    ('(void * __ptr32 * __ptr32 )&direct_input', '(void *)&direct_input'),
    ('((int)this_sector->camera_flashes)++', '(*(int *)&this_sector->camera_flashes)++'),
    *((f'{function}(AUDIO_STREAM * __ptr32 stream', f'{function}(void * __ptr32 stream') for function in
      ('destroy_audio_stream', 'load_audio_stream_segment', 'update_audio_stream', 'pause_audio_stream', 'resume_audio_stream')),
    ('(void * __ptr32 stream, AUDIO_STREAM_SEGMENT * __ptr32 segment)', '(void * __ptr32 stream, void * __ptr32 segment)')]


def change_types(text):
    """long to int (not long long or long double), outside comments and strings."""
    code = x64ptr.code_only(text)
    for m in reversed(list(re.finditer(r'\blong\b(?!\s+(?:long|double)\b)(?<!long long)', code))):
        if not re.search(r'\blong\s+$', code[:m.start()][-20:]):
            integer = re.match(r'\s+int\b', code[m.end():])
            text = text[:m.start()] + ('' if integer else 'int') + text[m.end():]
    for old, new in CHANGES:
        text = text.replace(old, new)
    return text


def fix_ir(text):
    """Clang can't do some things with 4-byte pointers for Linux: write an address into initialised data, call a function through one in memory, copy or
    clear a large block. Say these in another way."""
    lines, number, blocks = [], 0, set()

    def wide(arguments):
        nonlocal number
        arguments = re.sub(r'ptr addrspace\(27\d\)((?: [a-z_]+(?:\([^()]*\)| \d+)?)*) addrspacecast \(ptr (@[\w.$]+|getelementptr [^()]*\([^()]*\)) to ptr addrspace\(27\d\)\)', r'ptr\1 \2', arguments)
        while a := re.search(r'ptr addrspace\((27\d)\)((?: [a-z_]+(?:\([^()]*\)| \d+)?)*) (%[\w.]+)', arguments):
            number += 1
            lines.append(f'  %call32.{number} = addrspacecast ptr addrspace({a[1]}) {a[3]} to ptr')
            arguments = f'{arguments[:a.start()]}ptr{a[2]} %call32.{number}{arguments[a.end():]}'
        return arguments

    text = re.sub(r'bitcast (ptr addrspace\(27\d\) \S+ to ptr\b)', r'addrspacecast \1', text)
    for line in text.split('\n'):
        if line.startswith('@'):
            line = re.sub(r'addrspacecast \((ptr (?:@[\w.$]+|getelementptr [^()]*\([^()]*\))) to (ptr addrspace\(27\d\))\)', r'inttoptr (i32 ptrtoint (\1 to i32) to \2)', line)
        elif 'call' in line and (m := re.search(r'\bcall (.*?)(?<!ptr )addrspace\((27\d)\) (.*?)(%[\w.]+)\(', line)):
            number += 1
            lines.append(f'  %call32.{number} = addrspacecast ptr addrspace({m[2]}) {m[4]} to ptr')
            line = f'{line[:m.start()]}call {m[1]}{m[3]}%call32.{number}({line[m.end():]}'
        elif 'call' in line and (m := re.search(r'@llvm\.(memcpy|memmove|memset)(?:\.p\d+)+\.(i\d+)\((.*)\)', line)) and 'p27' in m[0]:
            name = f'@llvm.{m[1]}{".p0" * (2 - (m[1] == "memset"))}.{m[2]}'
            line = f'{line[:m.start()]}{name}({wide(m[3])}){line[m.end():]}'
            blocks.add(name)
        elif 'call' in line and (m := re.search(r' \(((?:[^()]|\([^()]*\))*), \.\.\.\) [@%][\w.]+\((.*)\)', line)):
            commas = [c.start() for c in re.finditer(',', m[2]) if m[2][:c.start()].count('(') == m[2][:c.start()].count(')')]
            fixed = m[1].count(',')
            if len(commas) > fixed:        # the C library takes 8 bytes for every pointer after the fixed parameters
                at = m.start(2) + commas[fixed]
                line = line[:at] + wide(line[at:m.end(2)]) + line[m.end(2):]
        lines.append(line)

    for name in blocks:
        if not re.search(rf'^declare .*{name}\(', text, re.M):
            lines.append(f'declare void {name}(ptr, {"i8" if "memset" in name else "ptr"}, {name[-3:]}, i1 immarg)')
    return '\n'.join(lines)


def make_folder():
    """The finished game without the game's files: they are copied into this folder by hand, and stay there when it is made again."""
    (FOLDER / 'licenses').mkdir(parents=True, exist_ok=True)
    files = [(OUT / 'fr3_de', 'fr3_de'), *((MODS / name, name) for name in ('README.txt', 'nixos.sh', 'nixos.nix')),
             *((library, library.name) for library in LIBRARIES.glob('*.so.*')), (SDL / 'LICENSE.txt', 'licenses/SDL3.txt'),
             (LIBRARIES / 'libvulkan-license.txt', 'licenses/Vulkan-loader.txt'), (FFMPEG / 'COPYING.LGPLv2.1', 'licenses/FFmpeg.txt')]
    for path, name in files:
        shutil.copy2(path, FOLDER / name)
    print(FOLDER)


def main():
    (OUT / 'obj').mkdir(parents=True, exist_ok=True)
    build64.copy_sources(OUT, change_types, f'{inspect.getsource(change_types)} {CHANGES}')
    sources = sorted([*(p for p in (OUT / 'src').rglob('*.c') if p.relative_to(OUT / 'src').parts[0] != 'int' and p.name not in REPLACED), *MODS.glob('*.c'), build64.MODS / 'vulkan.c'])
    if not build64.SHADERS.exists():
        x64shaders.build()
    flags = OUT / 'flags.txt'        # and the rewriting: other changes of this file don't compile everything again
    now = f'{FLAGS} {inspect.getsource(fix_ir)}'
    if not flags.exists() or flags.read_text() != now:
        flags.write_text(now)
    shared = max(p.stat().st_mtime for p in [*(OUT / 'src').rglob('*.h'), build64.MODS / 'x64.h', MODS / 'linux.h', flags])
    ours_shared = max(shared, *(p.stat().st_mtime for p in [*MODS.rglob('*.h'), build64.SHADERS]))

    def object_of(src):
        return OUT / 'obj' / '_'.join(src.relative_to(src.parent if src.parent in (MODS, build64.MODS) else OUT / 'src').with_suffix('.o').parts)

    def compile_c(src):
        ours = src.parent in (MODS, build64.MODS)
        obj = object_of(src)
        if obj.exists() and obj.stat().st_mtime > max(ours_shared if ours else shared, src.stat().st_mtime):
            return True, ''
        obj.unlink(missing_ok=True)
        if src.parent == build64.MODS:
            r = subprocess.run([ZIG, 'cc', *RENDERER, f'-I{SDL / "include"}', '-o', obj, src], capture_output=True, text=True, errors='replace')
            return r.returncode == 0, r.stderr
        ir = obj.with_suffix('.ll')
        r = subprocess.run([ZIG, 'cc', *FLAGS, f'-I{build64.MODS}', f'-I{MODS}', f'-I{SDL / "include"}', f'-I{OUT / "src" / "include"}', '-idirafter', FFMPEG / 'include', '-o', ir, src], capture_output=True, text=True, errors='replace')
        if r.returncode == 0:
            ir.write_bytes(fix_ir(ir.read_bytes().decode('utf-8')).encode('utf-8'))
            r = subprocess.run([ZIG, 'cc', *TARGET, '-Xclang', '-disable-llvm-passes', '-c', '-o', obj, ir], capture_output=True, text=True, errors='replace')
        return r.returncode == 0, r.stderr

    results = build.parallel(compile_c, sources)
    log = '\n'.join(text for _, text in results)
    (OUT / 'log.txt').write_text(log, encoding='utf-8')
    print(f'{sum(ok for ok, _ in results)} of {len(sources)} files compile')
    errors = collections.Counter(re.findall(r'error: (.*)', log))
    print('\n'.join(f'{n:5} {text[:170]}' for text, n in errors.most_common(40)))
    if any(not ok for ok, _ in results):
        sys.exit(1)
    objects = OUT / 'objects.txt'
    objects.write_text('\n'.join(sorted(object_of(src).as_posix() for src in sources)))
    r = subprocess.run([ZIG, 'cc', *TARGET, '-no-pie', '-o', OUT / 'fr3_de', f'@{objects}', LIBRARIES / 'libSDL3.so.0', LIBRARIES / 'libvulkan.so.1',
                        *(FFMPEG / 'lib' / f'lib{name}.a' for name in ('avformat', 'avcodec', 'avutil')), '-lm', '-lpthread',
                        '-Wl,--gc-sections', '-Wl,--allow-shlib-undefined', '-Wl,-rpath,$ORIGIN'], capture_output=True, text=True, errors='replace')
    (OUT / 'link.txt').write_text(r.stderr, encoding='utf-8')
    print('\n'.join(sorted(set(re.findall(r'(?:undefined|duplicate) symbol: .*', r.stderr)))[:60]) or r.stderr[:3000])
    print('linked' if r.returncode == 0 else 'not linked')
    if r.returncode == 0:
        make_folder()
    sys.exit(r.returncode)


if __name__ == '__main__':
    main()
