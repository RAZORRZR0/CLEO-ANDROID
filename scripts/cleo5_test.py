#!/usr/bin/env python3
"""Writes cleo5_test.csa, c5child.s, c5pc.cs and c5pcmem.cs (PC scripts) and cleo5_test.fxt: a CLEO script that checks the CLEO 5 opcodes (functions,
scripts, maths, text, files, ini, memory, entities, debugging) and shows how many checks passed, on screen and in
cleo.log. Every check passing shows "CLEO 5 test: all N passed"; otherwise "CLEO 5 test: failed after N" names the
last check that passed (the list prints when this runs). Usage: cleo5_test.py [output dir]"""
import struct, sys, os

code = bytearray()
labels, fixups = {}, []
names = []

class Target(str): pass

def op(n, *params):
    code.extend(struct.pack('<H', n))
    for p in params:
        if isinstance(p, Target):
            fixups.append((len(code) + 1, str(p)))
            p = b'\x01' + b'\0' * 4
        code.extend(p)

def i(v): return b'\x01' + struct.pack('<i', v)
def f(v): return b'\x06' + struct.pack('<f', v)
def lv(n): return b'\x03' + struct.pack('<H', n)
def gv(n): return b'\x02' + struct.pack('<H', n * 4)
def lsv(n): return b'\x11' + struct.pack('<H', n)   # a 16-byte string in locals n to n+3
def s8(t): return b'\x09' + t.encode().ljust(8, b'\0')
def sv(t): return b'\x0e' + bytes([len(t)]) + t.encode()
END = b'\x00'
def label(name): labels[name] = len(code)
def to(name): return Target(name)

PASSED, STR = 30, 32
def passed(name):
    names.append(name)
    op(0x004D, to('fail'))
    op(0x000A, lv(PASSED), i(1))
def check_int(name, var, value):
    op(0x00D6, b'\x04\x00'); op(0x0039, lv(var), i(value)); passed(name)
def check_float(name, var, value):
    op(0x00D6, b'\x04\x00'); op(0x0043, lv(var), f(value)); passed(name)
def check_nonzero(name, var):
    op(0x00D6, b'\x04\x00'); op(0x8039, lv(var), i(0)); passed(name)
def check(name, *opcode):
    op(0x00D6, b'\x04\x00'); op(*opcode); passed(name)
def check_not(name, n, *params):
    op(0x00D6, b'\x04\x00'); op(n | 0x8000, *params); passed(name)
def check_str(name, var, text):
    check(name, 0x2601, lsv(var), sv(text), i(0))

op(0x03A4, s8('CLEO5TS'))
op(0x0006, lv(PASSED), i(0))
op(0x0001, i(5000))

# CLEO functions
op(0x0AB1, to('fn_add'), i(2), i(3), i(4), lv(0), END); check_int('0AB1 call, 0AB2 return', 0, 7)
op(0x0AB1, to('fn_len'), i(1), sv('hello'), lv(0), END); check_int('0AB1 string argument', 0, 5)
check('2002 return with true', 0x0AB1, to('fn_with'), i(0), lv(0), END); check_int('2002 value', 0, 9)
check_not('2003 return fail', 0x0AB1, to('fn_fail'), i(0), END)
op(0x0AB1, to('fn_count'), i(3), i(1), i(2), i(3), lv(0), END); check_int('2000 argument count', 0, 3)
op(0x0006, lv(10), i(77)); op(0x0AB1, to('fn_locals'), i(0), END); check_int('locals restored', 10, 77)
op(0x0AB1, to('fn_ret'), i(0), END); op(0x0AB4, i(1), lv(0)); check_int('0051 returns from a function', 0, 66)
op(0x0AB1, to('fn_gosub'), i(0), lv(0), END); check_int('gosub inside a function', 0, 42)
op(0x0006, lv(11), i(0)); op(0x00D6, b'\x04\x00'); op(0x0039, lv(11), i(1))   # false
op(0x0AA0, to('sub_mark')); check_int('0AA0 gosub_if_false', 11, 1)

# maths and bits
op(0x0A8E, i(5), i(3), lv(0)); check_int('0A8E', 0, 8)
op(0x0A8F, i(5), i(3), lv(0)); check_int('0A8F', 0, 2)
op(0x0A90, i(5), i(3), lv(0)); check_int('0A90', 0, 15)
op(0x0A91, i(15), i(3), lv(0)); check_int('0A91', 0, 5)
op(0x0B10, i(12), i(10), lv(0)); check_int('0B10 and', 0, 8)
op(0x0B11, i(12), i(3), lv(0)); check_int('0B11 or', 0, 15)
op(0x0B12, i(12), i(10), lv(0)); check_int('0B12 xor', 0, 6)
op(0x0B14, i(17), i(5), lv(0)); check_int('0B14 mod', 0, 2)
op(0x0B15, i(-16), i(2), lv(0)); check_int('0B15 shr keeps the sign', 0, -4)
op(0x0B16, i(1), i(4), lv(0)); check_int('0B16 shl', 0, 16)
op(0x0006, lv(0), i(0xFF)); op(0x0B1E, lv(0), i(1)); check_int('0B1E sign_extend', 0, -1)
check('2700 is_bit_set', 0x2700, i(8), i(3))
op(0x0006, lv(0), i(0)); op(0x2701, lv(0), i(2)); check_int('2701 set_bit', 0, 4)
op(0x0AEE, f(2.0), f(10.0), lv(0)); check_float('0AEE pow', 0, 1024.0)
op(0x0AEF, f(8.0), f(2.0), lv(0)); check_float('0AEF log', 0, 3.0)
check('2704 is_truthy', 0x2704, i(3))
op(0x2705, i(4), i(4), i(4), lv(0), END); check_int('2705 pick_random_int', 0, 4)

# text
op(0x0AD3, lsv(STR), sv('a%db'), i(5), END); check_str('0AD3 format', STR, 'a5b')
check('2602 in text', 0x2602, sv('hello world'), sv('o w'), i(0))
check('2603 prefix', 0x2603, sv('hello'), sv('HE'), i(1))
check('2604 suffix', 0x2604, sv('hello'), sv('llo'), i(0))
check('2600 empty', 0x2600, sv(''))
op(0x2608, sv('four'), lv(0)); check_int('2608 length', 0, 4)
check('0AD4 scan_string', 0x0AD4, sv('12 34'), sv('%d %d'), lv(0), lv(1), lv(2), END)
check_int('0AD4 first', 1, 12); check_int('0AD4 second', 2, 34)
op(0x0AED, f(1.5), sv('%.1f'), lsv(STR)); check_str('0AED float format', STR, '1.5')
op(0x0ADB, i(411), lsv(STR)); check('0ADB vehicle name', 0x2601, lsv(STR), sv('INFERNU'), i(1))
op(0x0ACA, sv('CLEO 5 help text'))

# files and folders
check('0A9A open for writing', 0x0A9A, sv('cleo:c5test.txt'), sv('w'), lv(0))
check('0AD8 write string', 0x0AD8, lv(0), sv('line1\n'))
op(0x0A9B, lv(0))
check('0AAB file exists', 0x0AAB, sv('cleo:c5test.txt'))
check('0A9A open for reading', 0x0A9A, sv('CLEO\\c5test.txt'), sv('r'), lv(0))
op(0x0A9C, lv(0), lv(1)); check_int('0A9C size', 1, 6)
check('0AD7 read line', 0x0AD7, lv(0), lsv(STR), i(16)); check_str('0AD7 text', STR, 'line1')
op(0x0A9B, lv(0))
check('0B04 copy file', 0x0B04, sv('cleo:c5test.txt'), sv('cleo:c5copy.txt'))
check('0B02 move file', 0x0B02, sv('cleo:c5copy.txt'), sv('cleo:c5moved.txt'))
check('0B00 delete file', 0x0B00, sv('cleo:c5moved.txt'))
check('0AE5 create folder', 0x0AE5, sv('cleo:c5dir'))
check('0AE4 folder exists', 0x0AE4, sv('cleo:c5dir'))
check('0B01 delete folder', 0x0B01, sv('cleo:c5dir'), i(0))
check('0AE6 find first', 0x0AE6, sv('cleo:*.fxt'), lv(0), lsv(STR))
op(0x0AE8, lv(0))
check('0B00 delete', 0x0B00, sv('cleo:c5test.txt'))

# ini files
check('0AF1 write int', 0x0AF1, i(5), sv('cleo:c5test.ini'), sv('Main'), sv('Key'))
check('0AF0 read it back', 0x0AF0, sv('cleo:c5test.ini'), sv('main'), sv('KEY'), lv(0)); check_int('0AF0 value', 0, 5)
check('0AF5 write string', 0x0AF5, sv('text'), sv('cleo:c5test.ini'), sv('Main'), sv('Name'))
check('0AF4 read string', 0x0AF4, sv('cleo:c5test.ini'), sv('Main'), sv('Name'), lsv(STR)); check_str('0AF4 value', STR, 'text')
check('2801 delete key', 0x2801, sv('cleo:c5test.ini'), sv('Main'), sv('Key'))
check_not('key gone', 0x0AF0, sv('cleo:c5test.ini'), sv('Main'), sv('Key'), lv(0))
check('2800 delete section', 0x2800, sv('cleo:c5test.ini'), sv('Main'))
op(0x0B00, sv('cleo:c5test.ini'))

# memory: offsets added to a handle reach into the block, as with a PC pointer
op(0x0AC8, i(64), lv(0)); check_nonzero('0AC8 allocate', 0)
op(0x2402, lv(0), i(4), i(4), i(1234)); op(0x2401, lv(0), i(4), i(4), lv(1)); check_int('2401/2402 with offset', 1, 1234)
op(0x0A8E, lv(0), i(8), lv(2)); op(0x0A8C, lv(2), i(4), i(55), i(0))
op(0x2401, lv(0), i(8), i(4), lv(1)); check_int('0A8C at handle + 8', 1, 55)
op(0x0A8D, lv(2), i(4), i(0), lv(1)); check_int('0A8D at handle + 8', 1, 55)
op(0x2400, lv(0), lv(2), i(4)); check('2407 memory equal', 0x2407, lv(0), lv(2), i(4))
op(0x0AC9, lv(0))

# scripts
op(0x0AB3, i(0), i(0))
check('0A92 stream a script', 0x0A92, sv('c5child.s'), i(5), END)
op(0x0001, i(1000)); op(0x0AB4, i(0), lv(0)); check_int('child script ran with its argument', 0, 10)
op(0x0A9F, lv(0)); check_nonzero('0A9F this script', 0); check('2405 is running', 0x2405, lv(0))

# entities: the player
op(0x0A96, gv(3), lv(0)); check_nonzero('0A96 player pointer', 0)
op(0x0AB5, gv(3), lv(1), lv(2))
op(0x00A0, gv(3), lv(10), lv(11), lv(12))
check('0AE1 a ped near the player', 0x0AE1, lv(10), lv(11), lv(12), f(300.0), i(0), i(-1), lv(1))
op(0x0AD2, i(0), lv(1))

# debugging
op(0x00C3); op(0x0662, sv('write_debug ok')); op(0x00C4)
op(0x2101, sv('trace %d'), i(1), END)
op(0x2102, sv('cleo:c5log.txt'), i(1), sv('log %d'), i(2), END)
check('2102 log to file', 0x0AAB, sv('cleo:c5log.txt')); op(0x0B00, sv('cleo:c5log.txt'))
op(0x0002, to('pass'))

# functions the checks call
label('fn_add'); op(0x0A8E, lv(0), lv(1), lv(3)); op(0x0AB2, i(1), lv(3), END)
label('fn_len'); op(0x2608, lv(0), lv(1)); op(0x0AB2, i(1), lv(1), END)
label('fn_with'); op(0x2002, i(1), i(9), END)
label('fn_fail'); op(0x2003, END)
label('fn_count'); op(0x2000, lv(0)); op(0x0AB2, i(1), lv(0), END)
label('fn_locals'); op(0x0006, lv(10), i(1)); op(0x0AB2, END)
label('fn_ret'); op(0x0AB3, i(1), i(66)); op(0x0051)
label('fn_gosub'); op(0x0050, to('sub_42')); op(0x0AB2, i(1), lv(5), END)
label('sub_42'); op(0x0006, lv(5), i(42)); op(0x0051)
label('sub_mark'); op(0x0006, lv(11), i(1)); op(0x0051)

label('fail')
op(0x01E3, s8('C5T_BAD'), lv(PASSED), i(4000), i(1))
op(0x2101, sv('CLEO 5 test: failed after %d'), lv(PASSED), END)
op(0x0001, i(8000))
op(0x0002, to('fail'))
label('pass')
op(0x0006, lv(PASSED), i(len(names)))
op(0x01E3, s8('C5T_OK'), lv(PASSED), i(3000), i(1))	# short: the game hides script text under a big message
op(0x2101, sv('CLEO 5 test: all %d passed'), lv(PASSED), END)
label('show')
op(0x03F0, i(1))	# USE_TEXT_COMMANDS: 2605's lines, as 033E's, are drawn and cleared only with it
op(0x2605, f(320.0), f(80.0), sv('2605 ok: %d'), lv(PASSED), END)
op(0x0001, i(0))
op(0x0002, to('show'))

for at, name in fixups: code[at:at + 4] = struct.pack('<i', -labels[name])
out = sys.argv[1] if len(sys.argv) > 1 else '.'
open(os.path.join(out, 'cleo5_test.csa'), 'wb').write(code)
open(os.path.join(out, 'cleo5_test.fxt'), 'w').write('C5T_OK CLEO 5 test: all ~1~ passed\nC5T_BAD CLEO 5 test: failed after ~1~\n')
# the child: its first local is the argument; it leaves twice that in shared variable 0 and ends
child = bytearray()
def cop(n, *p):
    child.extend(struct.pack('<H', n))
    for x in p: child.extend(x)
cop(0x03A4, s8('C5CHILD')); cop(0x0A90, lv(0), i(2), lv(1)); cop(0x0AB3, i(0), lv(1)); cop(0x0A93)
open(os.path.join(out, 'c5child.s'), 'wb').write(child)
# a PC script: TIMERA is @32 there (@40 on 2.11), so it only counts up if the loader remaps it
pcs = bytearray()
def pop(n, *p):
    pcs.extend(struct.pack('<H', n))
    for x in p: pcs.extend(x)
pop(0x03A4, s8('C5PC')); pop(0x0001, i(4000)); pop(0x0006, lv(32), i(0)); pop(0x0001, i(1000))
pop(0x00D6, b'\x04\x00'); pop(0x0019, lv(32), i(800))	# @32 > 800
fail_at = len(pcs) + 2
pop(0x004D, i(0))
pop(0x0ACD, sv('PC script timer: ok'), i(5000)); pop(0x2101, sv('PC script timer: ok'), b'\x00'); pop(0x004E)
fail = len(pcs)
pop(0x0ACD, sv('PC script timer: not counting'), i(5000)); pop(0x2101, sv('PC script timer: not counting'), b'\x00'); pop(0x004E)
pcs[fail_at + 1:fail_at + 5] = struct.pack('<i', -fail)
open(os.path.join(out, 'c5pc.cs'), 'wb').write(pcs)
# a PC script with PC addresses: game speed (CTimer::ms_fTimeScale), FindPlayerPed, CWorld::FindGroundZForCoord
mem = bytearray(); mem_fix = []; mem_checks = []
def mop(n, *p):
    mem.extend(struct.pack('<H', n))
    for x in p:
        if isinstance(x, Target): mem_fix.append((len(mem) + 1, str(x))); x = b'\x01' + b'\0' * 4
        mem.extend(x)
def mcheck(name, *cond):
    mem_checks.append(name)
    mop(0x00D6, b'\x04\x00'); mop(*cond); mop(0x004D, Target('mfail')); mop(0x000A, lv(30), i(1))
mop(0x03A4, s8('C5PCMEM')); mop(0x0006, lv(30), i(0)); mop(0x0001, i(4500))
mop(0x0A8D, i(0xB7CB64), i(4), i(0), lv(0)); mcheck('0A8D game speed', 0x0039, lv(0), i(0x3F800000))
mop(0x0A8C, i(0xB7CB64), i(4), i(0x3F800000), i(0))
mcheck('0AA7 FindPlayerPed', 0x0AA7, i(0x56E210), i(1), i(1), i(-1), lv(1), END); mcheck('its result', 0x8039, lv(1), i(0))
mop(0x00A0, gv(3), lv(2), lv(3), lv(4))
mcheck('0AA7 FindGroundZForCoord', 0x0AA7, i(0x569660), i(2), i(2), lv(3), lv(2), lv(5), END)   # y, x: the last argument first
mop(0x0AE9, lv(6)); mcheck('0AE9 its float', 0x0021, lv(6), f(-200.0))
mop(0x0A8D, i(0xB7CB84), i(4), i(0), lv(7)); mop(0x0001, i(500)); mop(0x0A8D, i(0xB7CB84), i(4), i(0), lv(8))
mcheck('game time moves', 0x001D, lv(8), lv(7))
# ped fields at PC offsets: health +0x540 against 0226, armour +0x548 written and read back with 04DD
mop(0x0A96, gv(3), lv(10)); mop(0x0085, lv(11), lv(10)); mop(0x000A, lv(11), i(0x540))
mop(0x0A8D, lv(11), i(4), i(0), lv(12)); mop(0x0092, lv(14), lv(12)); mop(0x0226, gv(3), lv(13))
mcheck('PC ped health offset', 0x003B, lv(14), lv(13))
mop(0x0085, lv(11), lv(10)); mop(0x000A, lv(11), i(0x548)); mop(0x0A8D, lv(11), i(4), i(0), lv(16))
mop(0x0A8C, lv(11), i(4), f(50.0), i(0)); mop(0x04DD, gv(3), lv(15)); mop(0x0A8C, lv(11), i(4), lv(16), i(0))
mcheck('PC ped armour offset', 0x0039, lv(15), i(50))
mop(0x2101, sv('PC memory test: all %d passed, ground z %.1f'), lv(30), lv(6), END); mop(0x004E)
labels_mem = {'mfail': len(mem)}
mop(0x2101, sv('PC memory test: failed after %d'), lv(30), END); mop(0x004E)
for at, name in mem_fix: mem[at:at + 4] = struct.pack('<i', -labels_mem[name])
open(os.path.join(out, 'c5pcmem.cs'), 'wb').write(mem)
print('PC memory checks:', ', '.join(mem_checks))
print(f'{len(code)} bytes, {len(names)} checks')
for n, name in enumerate(names, 1): print(n, name)

# audio streams: c5tone.mp3 (3 s) and c5tone.wav (1 s), made by ffmpeg next to the scripts
import subprocess
for name, secs in (('c5tone.mp3', 3), ('c5tone.wav', 1)):
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', f'sine=frequency=440:duration={secs}',
                    '-ac', '2', '-ar', '44100'] + (['-c:a', 'pcm_s16le'] if name.endswith('wav') else ['-b:a', '128k']) +
                   [os.path.join(out, name)], check=True)
au = bytearray(); au_fix = []; au_checks = []
def aop(n, *p):
    au.extend(struct.pack('<H', n))
    for x in p:
        if isinstance(x, Target): au_fix.append((len(au) + 1, str(x))); x = b'\x01' + b'\0' * 4
        au.extend(x)
def acheck(name, *cond):
    au_checks.append(name)
    aop(0x00D6, b'\x04\x00'); aop(*cond); aop(0x004D, Target('afail')); aop(0x000A, lv(30), i(1))
aop(0x03A4, s8('C5AUDIO')); aop(0x0006, lv(30), i(0)); aop(0x0001, i(4000))
acheck('0AAC load mp3', 0x0AAC, sv('cleo:c5tone.mp3'), lv(0))
aop(0x0AAF, lv(0), lv(1)); acheck('0AAF length', 0x0039, lv(1), i(3))
aop(0x2509, lv(0), lv(2)); acheck('2509 type', 0x0039, lv(2), i(1))
aop(0x0AAD, lv(0), i(1)); aop(0x0001, i(1200))
acheck('2500 playing', 0x2500, lv(0))
aop(0x2507, lv(0), lv(3)); acheck('2507 progress moves', 0x0021, lv(3), f(0.25))
aop(0x250C, lv(0), f(2.5)); aop(0x250B, lv(0), lv(4)); acheck('250C seek', 0x0021, lv(4), f(2.4))
aop(0x0001, i(1500)); aop(0x0AB9, lv(0), lv(5)); acheck('0AB9 stopped at the end', 0x0039, lv(5), i(-1))
acheck('0AC1 load 3d wav', 0x0AC1, sv('cleo:c5tone.wav'), lv(6))
aop(0x0AC4, lv(6), gv(3)); aop(0x0AC0, lv(6), i(1)); aop(0x0AAD, lv(6), i(1)); aop(0x0001, i(1600))
aop(0x0AB9, lv(6), lv(7)); acheck('looped 3d still playing', 0x0039, lv(7), i(1))
aop(0x0AAD, lv(6), i(0)); aop(0x0AB9, lv(6), lv(7)); acheck('0AAD stop', 0x0039, lv(7), i(-1))
aop(0x0AAE, lv(0)); aop(0x0AAE, lv(6))
acheck('missing file fails', 0x8AAC, sv('cleo:c5nope.mp3'), lv(8))
aop(0x2101, sv('Audio test: all %d passed'), lv(30), END); aop(0x004E)
labels_au = {'afail': len(au)}
aop(0x2101, sv('Audio test: failed after %d'), lv(30), END); aop(0x004E)
for at, name in au_fix: au[at:at + 4] = struct.pack('<i', -labels_au[name])
open(os.path.join(out, 'c5audio.csa'), 'wb').write(au)
print('Audio checks:', ', '.join(au_checks))
