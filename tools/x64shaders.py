"""The shaders of the 64-bit build's Vulkan renderer (src/x64/vulkan.c): translates the game's compiled Direct3D shaders (vs_1_1, ps_1_1, ps_2_0) to
GLSL, compiles them and ours in src/x64/shaders with the Vulkan SDK's glslc and writes them as arrays to build64/shaders.h. The renderer finds a
shader by the hash of its Direct3D code. build64.py calls build(); on its own: python tools/x64shaders.py [part of a name] prints the GLSL."""
import os, pathlib, re, struct, subprocess, sys

from build import ROOT, parallel

SDK = pathlib.Path(os.environ.get('VULKAN_SDK', ROOT / '3rdparty' / 'vulkansdk'))
GAME = ROOT / 'build64' / 'run'
OURS = ROOT / 'src' / 'x64' / 'shaders'
OUT = ROOT / 'build64' / 'shaders'
INPUTS = {(0, 0): 'v_position', (1, 0): 'v_weights', (2, 0): 'v_indices', (3, 0): 'v_normal', (6, 0): 'v_tangent', (10, 0): 'v_diffuse', (10, 1): 'v_specular',
          **{(5, i): f'v_texture[{i}]' for i in range(8)}}
SCALAR = {6: 'rcp({0}.x)', 7: 'rsq({0}.x)', 14: 'exp2({0}.x)', 15: 'log_({0}.x)', 32: 'pow(abs({0}.x), {1}.x)', 8: 'dot({0}.xyz, {1}.xyz)', 9: 'dot({0}, {1})'}
VECTOR = {1: '{0}', 2: '{0} + {1}', 3: '{0} - {1}', 4: '{0} * {1} + {2}', 5: '{0} * {1}', 10: 'min({0}, {1})', 11: 'max({0}, {1})',
          12: 'vec4(lessThan({0}, {1}))', 13: 'vec4(greaterThanEqual({0}, {1}))', 18: 'mix({2}, {1}, {0})', 19: 'fract({0})', 36: '{0} * rsq(dot({0}.xyz, {0}.xyz))'}
MATRIX = {20: (4, 4), 21: (4, 3), 22: (3, 4), 23: (3, 3), 24: (3, 2)}
HELPERS = '''float rcp(float x) { return x == 0.0 ? BIG : 1.0 / x; }
float rsq(float x) { return x == 0.0 ? BIG : inversesqrt(abs(x)); }
float log_(float x) { return x == 0.0 ? -BIG : log2(abs(x)); }
'''


def fnv(words):
    h = 0x811c9dc5
    for w in words:
        h = (h ^ w) * 0x01000193 & 0xffffffff
    return h


def tokens(data):
    """The shader's words up to and with the end token; the renderer hashes the same ones."""
    words = struct.unpack(f'<{len(data) // 4}I', data[:len(data) // 4 * 4])
    at = 1
    while words[at] != 0xffff:
        if words[at] & 0xffff == 0xfffe:
            at += 1 + (words[at] >> 16 & 0x7fff)
        elif words[at] & 0xffff == 0x51:
            at += 6
        else:
            at += 1
            while words[at] >> 31:
                at += 1
    return words[:at + 1]


def translate(words):
    pixel, major = words[0] >> 16 == 0xffff, words[0] >> 8 & 255
    constants = 'pc' if pixel else 'vc'
    defined, body, inputs, at = {}, [], {}, 1

    def register(w, relative=''):
        kind, n = (w >> 28 & 7) | (w >> 8 & 0x18), w & 0x7ff
        if kind == 2:
            if relative:
                return f'{constants}.c[clamp({n} + a0, 0, 95)]'
            if n in defined:
                return defined[n]
            return f'clamp(pc.c[{n}], -1.0, 1.0)' if pixel and major == 1 else f'{constants}.c[{n}]'
        if pixel:
            return {0: f'r{n}', 1: f'vertex_colour({n})', 3: f't{n}', 8: 'r0' if major == 1 else 'o0', 10: f's{n}'}[kind]
        return {0: f'r{n}', 1: f'v{n}', 3: 'a0', 4: {0: 'oPos', 1: 'oFog', 2: 'oPts'}.get(n), 5: f'oD{n}', 6: f'oT{n}'}[kind]

    def operand(w, add=0):
        modifier, swizzle = w >> 24 & 15, w >> 16 & 255
        assert modifier in (0, 1), f'source modifier {modifier}'
        name = register(w + add, 'a0' if w >> 13 & 1 else '')
        letters = ''.join('xyzw'[swizzle >> i * 2 & 3] for i in range(4))
        return ('-' if modifier else '') + name + ('' if letters == 'xyzw' else '.' + letters)

    while words[at] != 0xffff:
        op = words[at] & 0xffff
        if op == 0xfffe:
            at += 1 + (words[at] >> 16 & 0x7fff)
            continue
        if op == 0x51:
            defined[words[at + 1] & 0x7ff] = 'vec4({}, {}, {}, {})'.format(*(repr(f) for f in struct.unpack('<4f', struct.pack('<4I', *words[at + 2:at + 6]))))
            at += 6
            continue
        assert not words[at] >> 30 & 1, 'co-issued instruction'
        p, at = [], at + 1
        while words[at] >> 31:
            p.append(words[at])
            at += 1
        if op == 0:
            continue
        if op == 31:
            if not pixel:
                inputs[p[1] & 0x7ff] = INPUTS[p[0] & 15, p[0] >> 16 & 15]
            elif (p[1] >> 28 & 7 | p[1] >> 8 & 0x18) == 10:
                assert p[0] >> 27 & 15 == 2, 'only 2D samplers'
            continue
        target, mask = register(p[0]), ''.join(c for i, c in enumerate('xyzw') if p[0] >> 16 + i & 1)
        assert not p[0] >> 24 & 15, 'result shift'
        a = [f'({operand(w)})' for w in p[1:]]
        if op in MATRIX:
            size, rows = MATRIX[op]
            part = '' if size == 4 else '.xyz'
            value = 'vec4(' + ', '.join([f'dot({a[0]}{part}, ({operand(p[2], i)}){part})' for i in range(rows)] + ['0.0'] * (4 - rows)) + ')'
        elif op == 66:
            n = p[0] & 0x7ff if major == 1 else p[2] & 0x7ff
            if major == 2 and n == 2:
                value = f'((st.stages[2].w & 2u) != 0u ? texture(cube_textures[2], in_texture[7].xyz * mat3(st.view)) : texture(flat_textures[2], {a[0]}.xy))'
            else:
                value = f'texture(flat_textures[{n}], ' + (f'in_texture[{n}].xy)' if major == 1 else f'{a[0]}.xy)')
        elif op in SCALAR:
            value = f'vec4({SCALAR[op].format(*a)})'
        else:
            value = VECTOR[op].format(*a)
        if p[0] >> 20 & 1:
            value = f'clamp({value}, 0.0, 1.0)'
        if target == 'a0':
            body.append(f'a0 = int(floor(({value}).x));')
        elif target in ('oFog', 'oPts'):
            body.append(f'{target} = ({value}).{mask[0]};')
        else:
            stmt = f'{target} = {value};' if len(mask) == 4 else f'{target}.{mask} = ({value}).{mask};'
            if not pixel and stmt == 'r6.z = (max((r6.zzzz), (-r6.zzzz))).z;':
                body.append('oT7.xyz = r6.xyz;')
            elif not pixel and stmt == 'r6.z = (max((r4.zzzz), (-r4.zzzz))).z;':
                body.append('oT7.xyz = vec3(r6.x, r6.y, r4.z);')
            body.append(stmt)

    temporaries = [f'vec4 r{i} = vec4(0.0);' for i in range(12)]
    if pixel:
        start = temporaries + [f'vec4 t{i} = in_texture[{i}];' for i in range(8)] + ['vec4 o0 = vec4(0.0);']
        end = [f'finish({"r0" if major == 1 else "o0"});']
    else:
        start = [*temporaries, 'int a0 = 0;', 'vec4 oPos = vec4(0.0), oD0 = vec4(1.0), oD1 = vec4(0.0);', 'float oFog = 1.0, oPts = 1.0;',
                 *(f'vec4 oT{i} = vec4(0.0, 0.0, 0.0, 1.0);' for i in range(8)), *(f'vec4 v{n} = {name};' for n, name in inputs.items())]
        end = [*(f'out_texture[{i}] = oT{i};' for i in range(8)), 'finish(oPos, oD0, oD1, oFog);']
    return pixel, HELPERS + 'void main()\n{\n' + ''.join(f'\t{line}\n' for line in start + body + end) + '}\n'


def build():
    """Writes shaders.h when a shader or this file is newer."""
    header = OUT.parent / 'shaders.h'
    game = sorted(p for p in GAME.rglob('*') if p.suffix.lower() in ('.vso', '.pso'))
    ours = sorted(OURS.iterdir())
    if not game:
        sys.exit(f'No shaders: {GAME} needs the game data')
    if header.exists() and header.stat().st_mtime > max(p.stat().st_mtime for p in [*game, *ours, pathlib.Path(__file__)]):
        return
    OUT.mkdir(parents=True, exist_ok=True)
    common = {name: (OURS / f'{name}.glsl').read_text() for name in ('common', 'vertex', 'pixel', 'depth')}
    work = {}
    for number, name in enumerate(('fixed', 'gamma')):  # the number is in place of the hash
        for end in ('vert', 'frag'):
            work[f'{name}.{end}'] = end == 'frag', number, (OURS / f'{name}.{end}').read_text()
    for number, name in enumerate(('occlusion', 'apply', 'detail')):
        for multisampled in (0, 1):
            work[f'{name}{multisampled}.frag'] = True, 2 + number * 2 + multisampled, '#define MULTISAMPLED\n' * multisampled + common['depth'] + (OURS / f'{name}.frag').read_text()
    for path in game:
        words = tokens(path.read_bytes())
        h = fnv(words)
        pixel, text = translate(words)
        work.setdefault(f'game_{h:08x}', (pixel, h, f'// {path.relative_to(GAME).as_posix()}\n{text}'))

    def compile_shader(item):
        name, (pixel, h, text) = item
        source, binary = OUT / f'{name}.glsl', OUT / f'{name}.spv'
        source.write_text('#version 450\n' + common['common'] + common['pixel' if pixel else 'vertex'] + text)
        r = subprocess.run([str(SDK / 'Bin' / 'glslc.exe'), f'-fshader-stage={"frag" if pixel else "vert"}', '--target-env=vulkan1.3', '-O', str(source), '-o', str(binary)],
                           capture_output=True, text=True)
        if r.returncode:
            sys.exit(f'{name}: {r.stderr[:2000]}')
        code = binary.read_bytes()
        symbol = 'spirv_' + name.replace('.', '_')
        return f'static const unsigned int {symbol}[] = {{{",".join(map(hex, struct.unpack(f"<{len(code) // 4}I", code)))}}};', f'\t{{{h:#x}, {int(pixel)}, sizeof({symbol}), {symbol}}},'

    done = parallel(compile_shader, list(work.items()))
    header.write_text('\n'.join(['/* written by tools/x64shaders.py */', *(d[0] for d in done), 'static const struct { unsigned int hash; int pixel; unsigned int size; const unsigned int *code; } shaders[] =',
                                 '{', *(d[1] for d in done), '};', '']))
    print(f'{len(game)} game shaders ({len(work) - 10} different) and 10 of ours compiled for Vulkan')


if __name__ == '__main__':
    if len(sys.argv) > 1:
        for path in sorted(GAME.rglob('*')):
            if path.suffix.lower() in ('.vso', '.pso') and sys.argv[1].lower() in path.as_posix().lower():
                print(f'// {path}\n{translate(tokens(path.read_bytes()))[1]}')
    else:
        build()
