#!/usr/bin/env python3
"""Writes src/pc_map.h: PC SA 1.0 US addresses of functions and variables, from Plugin SDK
(github.com/DK22Pac/plugin-sdk, plugin_sa/game_sa), each with the 2.11 symbol of the same name, so PC scripts' calls
and memory accesses reach 2.11's. Usage: gen_pc_map.py <plugin-sdk>/plugin_sa/game_sa <libGame.so> <gta_sa.exe 1.0 US> [llvm-nm]

A function is matched by its qualified name, and among overloads by its parameter count; a variable by its name.
Names 2.11 doesn't have, or has more than one way, are left out (the count is printed), and so is an address the exe
doesn't have where it should be: a function outside its code (a vtable slot, a value read from a body), a variable in it."""
import os, re, struct, subprocess, sys, collections

sdk, lib, exe = sys.argv[1], sys.argv[2], sys.argv[3]
nm = sys.argv[4] if len(sys.argv) > 4 else os.path.expanduser(
    '~/Library/Android/sdk/ndk/27.3.13750724/toolchains/llvm/prebuilt/darwin-x86_64/bin/llvm-nm')

ADDR = r'0x[0-9A-Fa-f]{5,7}'

def strip_comments(s):
    return re.sub(r'/\*.*?\*/', '', s, flags=re.S)

def split_params(p):
    p = p.strip()
    if not p or p == 'void': return []
    out, depth, cur = [], 0, ''
    for c in p:
        if c in '<(': depth += 1
        if c in '>)': depth -= 1
        if c == ',' and depth == 0: out.append(cur); cur = ''
        else: cur += c
    return [x.strip() for x in out + [cur] if x.strip()]

funcs, vars_ = {}, {}   # pc address -> (qualified name, parameter count) / qualified name

for fn in sorted(os.listdir(sdk)):
    if not fn.endswith('.cpp'): continue
    src = open(os.path.join(sdk, fn), encoding='latin1').read()
    defines = dict(re.findall(r'#define\s+(\w+)\s*=?\s*(' + ADDR + r')', src))
    # "// Converted from <conv> <ret> Class::Name(params) 0xADDR": the address with the definition's own name
    for name, params, addr in re.findall(r'//\s*Converted from .*?([\w:~]+(?:::operator\s*\S+?)?)\s*\(([^)]*)\)[^\n]*?(' + ADDR + r')\s*$', src, re.M):
        funcs.setdefault(int(addr, 16), (name, len(split_params(params))))
    code = strip_comments(re.sub(r'//[^\n]*', '', src))
    # definitions at the top level: a header, then a body whose first address (or FUNC_ macro) is the one it calls
    for m in re.finditer(r'^[A-Za-z_][^\n;{}()=]*?\b((?:\w+::)*~?\w+)\s*\(([^;{}]*?)\)\s*(?:const\s*)?\{', code, re.M):
        name, params = m.group(1), m.group(2)
        if name in ('if', 'for', 'while', 'switch', 'return'): continue
        depth, i = 1, m.end()
        while i < len(code) and depth:
            depth += {'{': 1, '}': -1}.get(code[i], 0); i += 1
        body = code[m.end():i]
        a = re.search(r'(' + ADDR + r')|\b(FUNC_\w+)', body)
        if not a: continue
        addr = int(a.group(1), 16) if a.group(1) else int(defines.get(a.group(2), '0'), 16)
        if addr: funcs.setdefault(addr, (name, len(split_params(params))))
    # variables: "T& C::v = *(T*)0x...", "T* C::v = (T*)0x...", "T(&C::v)[n] = ...", GLOBAL_ADDRESS_BY_VERSION(0x...)
    for line in code.split('\n'):
        if '(' not in line or '=' not in line or not re.match(r'[A-Za-z_]', line): continue
        m = re.match(r'[^=(]*?[\s&*(]((?:\w+::)+\w+|\w+)\)?(?:\[[^\]]*\])*\s*=\s*.*?(' + ADDR + r')', line)
        if m and not re.match(r'.*\)\s*\{', line):
            vars_.setdefault(int(m.group(2), 16), m.group(1))

# 2.11's exported names: qualified name -> [(mangled, parameter count)], code and data apart
out = subprocess.run([nm, '-D', '--defined-only', lib], capture_output=True, text=True).stdout
mangled = [(l.split()[-1], l.split()[-2]) for l in out.splitlines() if len(l.split()) >= 3]
dem = subprocess.run([os.path.join(os.path.dirname(nm), 'llvm-cxxfilt'), '-n'], input='\n'.join(m for m, _ in mangled),
                     capture_output=True, text=True).stdout.splitlines()
code_syms, data_syms = collections.defaultdict(list), collections.defaultdict(list)
for (m, kind), d in zip(mangled, dem):
    if '(' in d:
        depth, cut = 0, None
        for i, c in enumerate(d):  # the parameter list: the last top-level "(...)"
            if c == '(':
                if depth == 0: cut = i
                depth += 1
            elif c == ')': depth -= 1
        q, params = d[:cut], d[cut + 1:d.rfind(')')]
        code_syms[q].append((m, len(split_params(params))))
    elif kind in 'DBdbVv':
        data_syms[d].append(m)

# the exe's sections: (start, end, code)
b = open(exe, 'rb').read()
pe = struct.unpack_from('<I', b, 0x3C)[0]
count, opt = struct.unpack_from('<H', b, pe + 6)[0], struct.unpack_from('<H', b, pe + 20)[0]
image = struct.unpack_from('<I', b, pe + 24 + 28)[0]
sections = []
for i in range(count):
    o = pe + 24 + opt + i * 40
    vsize, va, rsize = struct.unpack_from('<III', b, o + 8)
    sections.append((image + va, image + va + max(vsize, rsize), bool(struct.unpack_from('<I', b, o + 36)[0] & 0x20000000)))
def is_code(a):
    for start, end, code in sections:
        if start <= a < end: return code
    return None  # not in the exe

rows, missing, ambiguous, misplaced = [], 0, 0, 0
for addr, (name, n) in sorted(funcs.items()):
    cands = code_syms.get(name, [])
    if len(cands) > 1: cands = [c for c in cands if c[1] == n] or cands
    if len(cands) > 1 and len({c[0] for c in cands}) > 1: ambiguous += 1; continue
    if not cands: missing += 1; continue
    if is_code(addr) is not True: misplaced += 1; continue
    rows.append((addr, cands[0][0], 0))
for addr, name in sorted(vars_.items()):
    if addr in funcs: continue
    cands = data_syms.get(name, [])
    if len(cands) != 1: missing += 1; continue
    if is_code(addr) is not False: misplaced += 1; continue
    rows.append((addr, cands[0], 1))
rows.sort()

path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'pc_map.h')
with open(path, 'w') as f:
    f.write('// Generated by scripts/gen_pc_map.py from Plugin SDK (github.com/DK22Pac/plugin-sdk, MIT) and libGame.so 2.11\'s\n'
            '// symbols: PC SA 1.0 US addresses with the 2.11 symbol of the same name. Sorted by address.\n'
            '#pragma once\n#include <cstdint>\n\nstruct PcSymbol { uint32_t pc; uint8_t data; const char *symbol; };\n'
            'const PcSymbol kPcSymbols[] = {\n')
    for addr, sym, data in rows: f.write('\t{ 0x%06X, %d, "%s" },\n' % (addr, data, sym))
    f.write('};\n')
print(f'{len(funcs)} PC functions and {len(vars_)} variables in Plugin SDK; '
      f'{sum(1 for r in rows if not r[2])} functions and {sum(1 for r in rows if r[2])} variables matched; '
      f'{missing} not in 2.11, {ambiguous} overloaded, {misplaced} not where the exe has them')
