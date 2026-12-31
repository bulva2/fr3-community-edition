"""Build build64/fr3_de64.exe with Visual Studio: 64-bit, drawing with Vulkan (src/x64). The sources are the 32-bit version's, with _WIN64 defined;
x64ptr.py makes their pointers 4 bytes in the copies that are compiled, because the game's data has room for no more.
Usage: python tools/build64.py [folder of the game to copy the exe to]   (all messages: build64/log.txt)"""
import collections, os, pathlib, pickle, re, shutil, subprocess, sys
import build, x64obj, x64ptr, x64shaders

NAME = 'fr3_de64'
OUT = build.ROOT / 'build64'
SHADERS = OUT / 'shaders.h'
MODS = build.ROOT / 'src' / 'x64'
VSWHERE = pathlib.Path(os.environ.get('ProgramFiles(x86)', '')) / 'Microsoft Visual Studio/Installer/vswhere.exe'
# /guard:cf isn't for safety: without it Visual C++ reads 8 bytes when it calls a function through a 4-byte pointer.
# /J: Watcom's char is unsigned. The code page is Latin-1, so that strings keep their bytes.
FLAGS = ['/nologo', '/c', '/TC', '/J', '/W3', '/O2', '/Oi-', '/GS-', '/guard:cf', '/Gy', '/Z7', '/fp:precise', '/source-charset:.28591', '/execution-charset:.28591',
         '/D_CRT_SECURE_NO_WARNINGS', '/D_CRT_NONSTDC_NO_WARNINGS', '/wd4068', '/wd4244', '/wd4305', '/wd4267', '/wd4101', '/wd4024', '/wd4022', '/FIx64.h']

LIBRARIES = ['kernel32', 'user32', 'gdi32', 'advapi32', 'ole32', 'oleaut32', 'version', 'winmm', 'ws2_32', 'comdlg32', 'dsound', 'dbghelp', 'legacy_stdio_definitions']


def environment():
    root = subprocess.run([VSWHERE, '-latest', '-products', '*', '-property', 'installationPath'], capture_output=True, text=True).stdout.strip()
    if not root:
        sys.exit('Visual Studio with the C++ tools is needed.')
    out = subprocess.run(f'"{root}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul && set', shell=True, capture_output=True, text=True, errors='replace').stdout
    return dict(line.split('=', 1) for line in out.splitlines() if '=' in line)


def compiler(env):
    return next(str(p) for d in env.get('Path', env.get('PATH', '')).split(';') if (p := pathlib.Path(d) / 'cl.exe').exists())


def copy_sources(out=OUT, change=lambda text: text, changes=''):
    """src/ with 4-byte pointers, to <out>/src. The #line directives are for the original's __LINE__ values: without them the debugger
    shows our lines. Files that stay the same aren't written again, so that their objects stay newer.
    change: what else to do to a file; changes: any value that is different when change does something else."""
    texts = {}
    for path in (build.ROOT / 'src').rglob('*.[ch]'):
        name = path.relative_to(build.ROOT / 'src')
        if name.parts[0] in ('x64', 'linux'):
            continue
        text = re.sub(r'(?m)^[ \t]*#line.*', '', path.read_bytes().decode('latin-1').replace('\r\n', '\n'))
        texts[name.as_posix()] = text
    names = x64ptr.type_names(texts.values())
    outputs = x64ptr.outputs(texts[name] for name in sorted(x64ptr.NATIVE))
    store = out / 'prepared.pickle'        # the finished texts of the last time: making them all takes 10 seconds
    rules = [sorted(names), sorted(outputs.items()), pathlib.Path(__file__).read_bytes(), pathlib.Path(x64ptr.__file__).read_bytes()]
    old_rules, old_changes, old = pickle.loads(store.read_bytes()) if store.exists() else (None, None, {})
    if old_rules != rules:
        old = {}
    new = {}

    for name, original in texts.items():
        same = old.get(name, ('',))[0] == original
        prepared = old[name][1] if same else original if name in x64ptr.NATIVE else x64ptr.wrap_outputs(x64ptr.shrink(original, names), outputs)
        text = old[name][2] if same and old_changes == changes else change(prepared)
        new[name] = original, prepared, text
        copy = out / 'src' / name
        copy.parent.mkdir(parents=True, exist_ok=True)
        text = text.encode('latin-1')
        if not copy.exists() or copy.read_bytes() != text:
            copy.write_bytes(text)

    for copy in (out / 'src').rglob('*.[ch]'):        # of files that are no longer in src
        if copy.relative_to(out / 'src').as_posix() not in texts:
            copy.unlink()

    if (new, changes) != (old, old_changes):
        store.write_bytes(pickle.dumps((rules, changes, new)))


def object_of(src):
    return OUT / 'obj' / '_'.join(src.relative_to(build.ROOT).with_suffix('.obj').parts)


def main():
    env = environment()
    cl = compiler(env)
    (OUT / 'obj').mkdir(parents=True, exist_ok=True)
    sources = sorted([*(p for p in (build.ROOT / 'src').rglob('*.c') if p.parent.name != 'linux'), *(build.ROOT / 'link').glob('*.c')])

    copy_sources()
    shaders = SHADERS
    if not shaders.exists() or shaders.stat().st_mtime < max(p.stat().st_mtime for p in [*(MODS / 'shaders').iterdir(), pathlib.Path(x64shaders.__file__)]):
        x64shaders.build()
    flags = OUT / 'flags.txt'
    if not flags.exists() or flags.read_text() != ' '.join(FLAGS):
        flags.write_text(' '.join(FLAGS))
    shared = max(p.stat().st_mtime for p in [*(OUT / 'src').rglob('*.h'), *MODS.glob('*.h'), flags, pathlib.Path(x64obj.__file__)])

    def compile_c(src):
        copy = OUT / 'src' / src.relative_to(build.ROOT / 'src') if src.is_relative_to(build.ROOT / 'src') and src.parent != MODS else src
        obj = object_of(src)
        messages = obj.with_suffix('.txt')
        if obj.exists() and messages.exists() and obj.stat().st_mtime > max(shared, copy.stat().st_mtime, shaders.stat().st_mtime if src.name == 'vulkan.c' else 0):
            return True, messages.read_text('utf-8')
        obj.unlink(missing_ok=True)
        r = subprocess.run([cl, *FLAGS, f'/I{MODS}', *([f'/I{x64shaders.SDK / "Include"}', f'/I{SHADERS.parent}'] if src.parent == MODS else [f'/I{OUT / "src" / "include"}']), f'/Fo{obj}', str(copy)], env=env, capture_output=True, text=True, errors='replace')
        if r.returncode == 0:
            messages.write_text(r.stdout, encoding='utf-8')
            obj.write_bytes(x64obj.fix(obj.read_bytes()))
        return r.returncode == 0, r.stdout

    results = build.parallel(compile_c, sources)
    log = '\n'.join(text for _, text in results)
    (OUT / 'log.txt').write_text(log, encoding='utf-8')
    messages = set(re.findall(r'^(.+?\(\d+\)): (?:fatal )?(error|warning) (C\d+): (.*)', log, re.M))  # a header's message once
    print(f'{sum(ok for ok, _ in results)} of {len(sources)} files compile')
    for (kind, code), n in collections.Counter((k, c) for _, k, c, _ in messages).most_common(25):
        print(f'{n:6} {kind} {code}  e.g. {next(f"{w}: {t}" for w, k, c, t in sorted(messages) if c == code)[:170]}')
    if any(not object_of(s).exists() for s in sources):
        sys.exit('Not linked: some files have no object yet.')
    (OUT / f'{NAME}.rsp').write_text('\n'.join([
        '/nologo', '/debug', f'/out:{NAME}.exe', f'/map:{NAME}.map', '/subsystem:windows', '/stack:1048576', '/incremental:no',
        f'/libpath:{x64shaders.SDK / "Lib"}', '/largeaddressaware:no', '/dynamicbase:no', '/fixed',  # the exe is below 2 GB: see x64ptr.py
        '/alternatename:physics_input_data_x64=physics_input_data',
        *(f'obj\\{object_of(s).name}' for s in sources), *(f'{lib}.lib' for lib in LIBRARIES)]))
    r = subprocess.run([str(pathlib.Path(cl).with_name('link.exe')), f'@{NAME}.rsp'], cwd=OUT, env=env, capture_output=True, text=True, errors='replace')
    (OUT / 'link.txt').write_text(r.stdout, encoding='utf-8')
    problems = sorted(set(re.findall(r'(?:error|warning) LNK\d+.*', r.stdout)))
    print('\n'.join(problems[:60]) or f'Linked {OUT.name}/{NAME}.exe, {(OUT / f"{NAME}.exe").stat().st_size:,} bytes')

    if r.returncode:
        sys.exit(1)
    # The linker only accepts 4-byte addresses in data with /largeaddressaware:no, but the drivers need the addresses above 2 GB: set the flag now.
    exe = bytearray((OUT / f'{NAME}.exe').read_bytes())
    exe[int.from_bytes(exe[60:64], 'little') + 22] |= 0x20
    (OUT / f'{NAME}.exe').write_bytes(exe)
    for folder in sys.argv[1:]:
        print('Copied to', shutil.copy2(OUT / f'{NAME}.exe', folder))


if __name__ == '__main__':
    main()
