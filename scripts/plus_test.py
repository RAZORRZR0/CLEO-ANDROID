#!/usr/bin/env python3
"""Writes plus_test.csa and plus_test.fxt: a CLEO script that checks the CLEO+ opcodes ported so far (math, lists,
memory, 0AC8) and shows on screen how many checks passed. Every check passing shows "CLEO+ test: all N passed";
otherwise "CLEO+ test: failed after N" names the last check that passed. Usage: plus_test.py [output dir]"""
import struct, sys, os

code = bytearray()
labels, fixups = {}, []

class Target(str): pass  # a label a parameter jumps to, filled in at the end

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
def s8(t): return b'\x09' + t.encode().ljust(8, b'\0')
def sv(t): return b'\x0e' + bytes([len(t)]) + t.encode()
def label(name): labels[name] = len(code)
def to(name): return Target(name)  # CLEO scripts jump to minus the offset from the script's start

PASSED = 30
checks = 0
def check_int(var, value):
    global checks; checks += 1
    op(0x00D6, b'\x04\x00')
    op(0x0039, lv(var), i(value))            # @var == value
    op(0x004D, to('fail'))
    op(0x000A, lv(PASSED), i(1))
def check_greater(var, value):  # @var > value
    global checks; checks += 1
    op(0x00D6, b'\x04\x00')
    op(0x0019, lv(var), i(value))
    op(0x004D, to('fail'))
    op(0x000A, lv(PASSED), i(1))
def check_less(var, value):  # value > @var
    global checks; checks += 1
    op(0x00D6, b'\x04\x00')
    op(0x001B, i(value), lv(var))
    op(0x004D, to('fail'))
    op(0x000A, lv(PASSED), i(1))
def check_cond(*opcode):  # the condition opcode must be true
    global checks; checks += 1
    op(0x00D6, b'\x04\x00')
    op(*opcode)
    op(0x004D, to('fail'))
    op(0x000A, lv(PASSED), i(1))
def check_float_greater(var, value):  # @var > value
    global checks; checks += 1
    op(0x00D6, b'\x04\x00'); op(0x0021, lv(var), f(value)); op(0x004D, to('fail')); op(0x000A, lv(PASSED), i(1))
def check_float_less(var, value):  # value > @var
    global checks; checks += 1
    op(0x00D6, b'\x04\x00'); op(0x0023, f(value), lv(var)); op(0x004D, to('fail')); op(0x000A, lv(PASSED), i(1))
def check_same(a, b):  # @a == @b
    global checks; checks += 1
    op(0x00D6, b'\x04\x00'); op(0x003B, lv(a), lv(b)); op(0x004D, to('fail')); op(0x000A, lv(PASSED), i(1))
def check_nonzero(var):
    global checks; checks += 1
    op(0x00D6, b'\x04\x00'); op(0x8039, lv(var), i(0)); op(0x004D, to('fail')); op(0x000A, lv(PASSED), i(1))
def check_float(var, value):
    global checks; checks += 1
    op(0x00D6, b'\x04\x00')
    op(0x0043, lv(var), f(value))            # @var == value (float)
    op(0x004D, to('fail'))
    op(0x000A, lv(PASSED), i(1))

op(0x03A4, s8('CLEOPLS'))
op(0x0006, lv(PASSED), i(0))
op(0x0001, i(5000))
# math
op(0x0EF7, i(15), i(0), i(10), lv(0)); check_int(0, 10)                       # CLAMP_INT
op(0x0EF4, f(2.5), f(0.0), f(1.0), lv(1)); check_float(1, 1.0)                # CLAMP_FLOAT
op(0x0EF3, f(2.0), f(4.0), f(0.5), lv(2)); check_float(2, 3.0)                # LERP
op(0x0E1F, f(0.5), i(1), i(0), lv(3)); check_float(3, 0.25)                   # EASE quadratic in
# quaternions in 0AC8 memory; MULTIPLY_QUATS is the game's CQuaternion::Multiply
op(0x0AC8, i(16), lv(4))
op(0x0D24, lv(4), f(0.0), f(0.0), f(0.0), f(2.0))                            # INITIALISE_QUAT
op(0x0D19, lv(4), lv(4))                                                      # GET_NORMALISED_QUAT
op(0x0AC8, i(16), lv(5))
op(0x0D1A, lv(4), lv(4), lv(5))                                               # MULTIPLY_QUATS
op(0x0D29, lv(5), lv(6), lv(7), lv(8), lv(9)); check_float(9, 1.0)            # GET_QUAT_ELEMENTS: w
# int list
op(0x0E72, i(0), lv(10))                                                      # CREATE_LIST
op(0x0E74, lv(10), i(7)); op(0x0E74, lv(10), i(9))                            # LIST_ADD
op(0x0E77, lv(10), lv(11)); check_int(11, 2)                                  # GET_LIST_SIZE
op(0x0E78, lv(10), i(1), lv(12)); check_int(12, 9)                            # GET_LIST_VALUE_BY_INDEX
op(0x0E7E, lv(10)); op(0x0E78, lv(10), i(0), lv(12)); check_int(12, 9)        # REVERSE_LIST
op(0x0E73, lv(10))                                                            # DELETE_LIST
# string list, read back into 0AC8 memory and checked with READ_STRUCT_PARAM
op(0x0E72, i(2), lv(13))
op(0x0E7B, lv(13), sv('ABC'))                                                 # LIST_ADD_STRING
op(0x0AC8, i(16), lv(14))
op(0x0E7A, lv(13), i(0), lv(14))                                              # GET_LIST_STRING_VALUE_BY_INDEX
op(0x0D38, lv(14), i(0), lv(15)); check_int(15, 0x00434241)                   # READ_STRUCT_PARAM: "ABC"
# memory
op(0x0D37, lv(14), i(1), i(1234))                                             # WRITE_STRUCT_PARAM
op(0x0D4E, lv(14), i(4), i(4), lv(16)); check_int(16, 1234)                   # READ_STRUCT_OFFSET
op(0x0D27, lv(14), lv(4), i(8))                                               # COPY_MEMORY
op(0x0D38, lv(4), i(1), lv(17)); check_int(17, 1234)
op(0x0AC9, lv(4)); op(0x0AC9, lv(5)); op(0x0AC9, lv(14))                      # FREE_MEMORY
# strings, in a 0AC8 buffer
op(0x0AC8, i(32), lv(23))
op(0x0D4D, sv('HELLO'), lv(23))                                               # COPY_STRING into the buffer
op(0x0D4C, lv(23), lv(24)); check_int(24, 5)                                  # GET_STRING_LENGTH
op(0x0EC3, lv(23))                                                            # SET_STRING_LOWER
check_cond(0x0EC4, i(0), lv(23), sv('ll'), lv(25)); check_int(25, 2)          # STRING_FIND: "hello"
check_cond(0x0E80, lv(23), sv('helXo'), i(5), i(1), sv('X'))                  # IS_STRING_EQUAL, X ignored
op(0x0EBC, i(42), i(0), i(1000000), lv(26)); op(0x0EBC, i(42), i(0), i(1000000), lv(27))
checks += 1; op(0x00D6, b'\x04\x00'); op(0x003B, lv(26), lv(27)); op(0x004D, to('fail')); op(0x000A, lv(PASSED), i(1))  # same seed, same number
op(0x0AC9, lv(23))
# local timer and counter: the game counts the local down through its mirror; both stay on screen
op(0x0006, lv(21), i(30000))
op(0x0E4E, lv(21), i(1))                                                      # DISPLAY_ONSCREEN_TIMER_LOCAL, down
op(0x0006, lv(22), i(5))
op(0x0E50, lv(22), i(0))                                                      # DISPLAY_ONSCREEN_COUNTER_LOCAL
op(0x0001, i(3000))
check_less(21, 29000); check_greater(21, 20000)
# entities: the player ($PLAYER_ACTOR) and a car made for the test; @21 and @22 are the timer's, left alone
op(0x008B, lv(0), gv(3))
op(0x0A96, lv(0), lv(1)); op(0x0AEA, lv(1), lv(2)); check_same(2, 0)          # GET_PED_POINTER, GET_PED_REF
op(0x0D39, lv(0), lv(3)); check_float_greater(3, 99.0)                        # GET_CHAR_MAX_HEALTH
op(0x0E5C, lv(0), lv(4)); check_float_greater(4, 1.0)                         # GET_CHAR_HEALTH_PERCENT
op(0x02AB, lv(0), i(1), i(0), i(1), i(0), i(1))                               # SET_CHAR_PROOFS
op(0x0EAC, lv(0), lv(5), lv(6), lv(7), lv(8), lv(9))                          # GET_CHAR_PROOFS
check_int(5, 1); check_int(6, 0); check_int(7, 1); check_int(8, 0); check_int(9, 1)
op(0x02AB, lv(0), i(0), i(0), i(0), i(0), i(0))
op(0x00A0, lv(0), lv(10), lv(11), lv(12))
check_cond(0x0EEA, lv(0), lv(10), lv(11), lv(12), f(0.5))                    # LOCATE_CHAR_DISTANCE_TO_COORDINATES
op(0x0EEE, lv(1), lv(13), lv(14), lv(15))                                     # GET_ENTITY_COORDINATES
check_cond(0x0EEA, lv(0), lv(13), lv(14), lv(15), f(0.5))
op(0x0247, i(400))
label('car_wait')
op(0x0001, i(50)); op(0x00D6, b'\x04\x00'); op(0x0248, i(400)); op(0x004D, to('car_wait'))  # until the model is in
op(0x000B, lv(11), f(30.0)); op(0x000B, lv(12), f(20.0))                      # 30 m away, 20 m up
op(0x00A5, i(400), lv(10), lv(11), lv(12), lv(16))                            # a Landstalker
op(0x0249, i(400))
op(0x0E12, lv(16), lv(17)); check_int(17, 0)                                  # GET_VEHICLE_SUBCLASS: automobile
op(0x0E61, lv(16), i(1)); op(0x0E00, lv(16), lv(17)); check_int(17, 1)       # SET_CAR_ALARM, GET_CAR_ALARM
op(0x0E61, lv(16), i(0))
op(0x0E5F, lv(16))                                                            # CAR_HORN, through CVehicle's vtable
op(0x0EFC, lv(16), lv(17)); check_greater(17, 1000); check_less(17, 1000000)  # GET_CAR_VALUE
check_cond(0x0E08, lv(16))                                                    # IS_CAR_SCRIPT_CONTROLLED
op(0x0EF6, lv(16), i(1)); check_cond(0x0EF5, lv(16))                          # SET_ and IS_CAR_OWNED_BY_PLAYER
check_cond(0x0E5B, lv(16), i(0), i(0), i(0), lv(17), lv(18), lv(19))          # GET_CAR_DUMMY_COORD: headlights
check_cond(0x0E82, lv(16), i(1))                                              # DOES_CAR_HAVE_PART_NODE: chassis
op(0x0ECF, lv(16), lv(17)); check_int(17, -1)                                 # GET_TIME_CAR_IS_DEAD
op(0x0EF9, lv(16), lv(17)); check_less(17, 40)                                # GET_CAR_ANIMGROUP
check_cond(0x0EA8, i(0), lv(17), lv(18))                                      # GET_ANY_CAR_NO_SAVE_RECURSIVE
op(0x00A6, lv(16))
# world
op(0x0E40, lv(23)); op(0x00BF, lv(25), lv(26)); check_same(23, 25)           # GET_CURRENT_HOUR
op(0x0E0E, lv(23), lv(24)); check_greater(23, 1000); check_greater(24, 500)   # GET_CURRENT_RESOLUTION
op(0x0E7F, i(400), lv(23)); check_int(23, 6)                                  # GET_MODEL_TYPE: vehicle
check_cond(0x0E9C, sv('landstal'), lv(23)); check_int(23, 400)               # GET_MODEL_BY_NAME
check_cond(0x0E84, i(22), i(1), lv(23))                                       # GET_WEAPONINFO: pistol
op(0x0E8A, lv(23), lv(24)); check_int(24, 2)                                  # its slot
op(0x0E88, lv(23), lv(24)); check_int(24, 17)                                 # its clip
op(0x0E64, lv(23)); check_less(23, 70); check_greater(23, -1)                 # GET_CURRENT_CAMERA_MODE
op(0x0F14, lv(23), lv(24)); check_float_less(24, 90.0); check_float_greater(24, -90.0)  # vertical input angle
op(0x0F0F, lv(23), lv(24)); check_float_greater(23, 0.1); check_float_less(23, 10.0)    # LOD multiplier
# a copy of this script from a label, with @0 = 5; it adds 1 and waits for @2
op(0x0E6F, to('child'), i(5), b'\x00')                                       # STREAM_CUSTOM_SCRIPT_FROM_LABEL
check_cond(0x0E70, lv(23))                                                    # GET_LAST_CREATED_CUSTOM_SCRIPT
op(0x0001, i(300))
op(0x0D2F, lv(23), i(0), lv(24)); check_int(24, 6)                            # GET_SCRIPT_VAR
op(0x0D2E, lv(23), i(2), i(1))                                                # SET_SCRIPT_VAR: ends it
# RETURN_TIMES: two gosubs deep, back to the first's caller
op(0x0006, lv(24), i(0))
op(0x0050, to('sub1'))
check_int(24, 2)
# intelligence and bones, on the player
op(0x0EFF, lv(0), lv(25), lv(26)); check_greater(25, -1); check_nonzero(26)   # GET_CHAR_SIMPLEST_ACTIVE_TASK
check_cond(0x0D30, lv(0), i(5), lv(25)); check_nonzero(25)                     # GET_CHAR_BONE: head
check_cond(0x0D0B, lv(0), i(5), lv(25)); check_nonzero(25)                     # GET_CHAR_BONE_MATRIX
# extended vars
check_cond(0x0E14, lv(0), sv('TESTVARS'), i(3))                                     # INIT_EXTENDED_CHAR_VARS
check_cond(0x0E15, lv(0), sv('TESTVARS'), i(2), i(77))                              # SET_EXTENDED_CHAR_VAR
check_cond(0x0E16, lv(0), sv('TESTVARS'), i(2), lv(25)); check_int(25, 77)          # GET_EXTENDED_CHAR_VAR
# events: one before each game process, one per ped processed with the ped in @28
op(0x0006, lv(27), i(0)); op(0x0006, lv(29), i(0))
op(0x0F0B, i(1), to('ev_game')); op(0x0EDA, i(1), to('ev_char'), lv(28))
op(0x0001, i(1000))
op(0x0F0B, i(0), to('ev_game')); op(0x0EDA, i(0), to('ev_char'), lv(28))
check_greater(27, 5); check_greater(29, 5); check_nonzero(28)
op(0x0006, lv(25), lv(27)); op(0x0001, i(300)); check_same(25, 27)            # and off again
# a CLEO blip at the player and dynamite on the player's head, left for the screenshot
op(0x0E2A, i(33), lv(10), lv(11), i(0), i(255), i(0), i(0), i(255), lv(25)); check_nonzero(25)  # ADD_CLEO_BLIP
op(0x0247, i(1654))
label('obj_wait')
op(0x0001, i(50)); op(0x00D6, b'\x04\x00'); op(0x0248, i(1654)); op(0x004D, to('obj_wait'))
op(0x0E2E, lv(0), i(1654), i(5), f(0.0), f(0.0), f(0.25), f(0.0), f(0.0), f(0.0), lv(26)); check_nonzero(26)
op(0x0002, to('pass'))

label('ev_game')
op(0x000A, lv(27), i(1)); op(0x0ED0)
label('ev_char')
op(0x000A, lv(29), i(1)); op(0x0ED0)

label('sub1')
op(0x000A, lv(24), i(1)); op(0x0050, to('sub2')); op(0x0006, lv(24), i(100)); op(0x0051)
label('sub2')
op(0x000A, lv(24), i(1)); op(0x0F0A, i(2))
label('child')
op(0x000A, lv(0), i(1))
label('child_wait')
op(0x0001, i(50))
op(0x00D6, b'\x04\x00'); op(0x0039, lv(2), i(1)); op(0x004D, to('child_wait'))
op(0x004E)

label('fail')
op(0x01E3, s8('CPT_BAD'), lv(PASSED), i(4000), i(1))
op(0x0001, i(8000))
op(0x0002, to('fail'))
label('pass')
op(0x0006, lv(PASSED), i(checks))
op(0x01E3, s8('CPT_OK'), lv(PASSED), i(600000), i(1))
label('show')  # DRAW_STRING each frame
op(0x0E62, sv('CLEO+ draw ok'), i(1), f(320.0), f(60.0), f(0.8), f(1.6), i(1), i(1))
op(0x0001, i(0))
op(0x0002, to('show'))

for at, name in fixups: code[at:at + 4] = struct.pack('<i', -labels[name])
out = sys.argv[1] if len(sys.argv) > 1 else '.'
open(os.path.join(out, 'plus_test.csa'), 'wb').write(code)
open(os.path.join(out, 'plus_test.fxt'), 'w').write('CPT_OK CLEO+ test: all ~1~ passed\nCPT_BAD CLEO+ test: failed after ~1~\n')
print(f'{len(code)} bytes, {checks} checks')
