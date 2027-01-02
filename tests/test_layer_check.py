#!/usr/bin/env python3
"""The raw WRAM offsets tools/layer_check.py counts: one example of each form, and of what stays out.

Run with python3 -m unittest discover -s tests. Reads no source of the game and no ROM.
"""

import importlib.util
from pathlib import Path
import sys
import unittest

PATH = Path(__file__).resolve().parent.parent / "tools" / "layer_check.py"
sys.path.insert(0, str(PATH.parent))
SPEC = importlib.util.spec_from_file_location("layer_check", PATH)
layer_check = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(layer_check)

# Accessors as the engine writes them: a function over a pointer, one over another accessor, a macro over a local
# pointer, one over a struct's bytes.
HELPERS = """
struct Host { uint8_t* mem; uint8_t* rom; uint8_t* sram; };
static unsigned rd16(const uint8_t* s, int a) { return s[a & 0xFFFF] | (s[(a + 1) & 0xFFFF] << 8); }
static void add16(uint8_t* s, int a, int n) { put(s, a, rd16(s, a) + n); }
#define SB(a) s[(a) & 0xFFFF]
static int romByte(const uint8_t* rom, int a) { return rom[a]; }
static int pw(const uint8_t* p, int off) { return p[off] | (p[off + 1] << 8); }
struct Bus { uint8_t* w; const uint8_t* cart; };
static uint8_t rd(const struct Bus* b, uint32_t a) { return b->w[a & 0xFFFF]; }
"""


def count(line):
    """{form: count} of one line inside a function that has WRAM pointers s and ram, a host h and a cartridge."""
    src = HELPERS + "static void f(uint8_t* s, uint8_t* ram, struct Host* h, const uint8_t* rom, int i) {\n" + line + "\n}\n"
    text = layer_check.strip_strings(layer_check.strip_comments(src))
    local, shared, members = layer_check.accessor_table({"f.c": text})
    found = layer_check.raw_offsets(text, *local["f.c"], shared, members)
    return {form: len(at) for form, at in found.items() if at}


class RawOffsetForms(unittest.TestCase):
    def check(self, cases):
        for line, want in cases:
            with self.subTest(line=line):
                self.assertEqual(count(line), want)

    def test_index(self):
        self.check([
            ("s[0x1D2A] = 0;", {"index": 1}),
            ("s[0x2980 + i] = 0;", {"index": 1}),
            ("s[i + 0x2980] = 0;", {"index": 1}),
            ("s[(0x5E4B + i) & 0xFFFF] = 0;", {"index": 1}),
            ("h->mem[0x1D2A] = s[0x0F00 + s[BR_PARTY_CHAR_ID]];", {"index": 2}),
        ])

    def test_bank(self):
        self.check([
            ("w8(m, 0x7E1B00 + i, 0);", {"bank": 1}),
            ("w8(sc->mem, 0x7F0C00 + i, r8(sc->mem, 0x7F0D00));", {"bank": 2}),
            ("lw16(h->mem, 0x7F6001u, 0);", {"bank": 1}),
            ("uint32_t a = 0x7F4000u + i;", {"bank": 1}),
            ("static const uint32_t STEP[2] = { 0x7E1900u, 0x7E1980u };", {"bank": 2}),
        ])

    def test_accessor(self):
        self.check([
            ("i = rd16(s, 0xAAFC);", {"accessor": 1}),
            ("i = rd16(h->mem, i * 2 + 0xAAFC);", {"accessor": 1}),
            ("add16(s, 0xB1D2, 1);", {"accessor": 1}),
            ("SB(0xB03A + i) = 0;", {"accessor": 1}),
            ("i = r8(m, WRAM_AT(0x1B00) + i);", {"accessor": 1}),
            ("i = pw(s, 0x1800 + i);", {"accessor": 1}),            # its parameter is called p: the call's pointer decides
            ("i = rd(bus, i | 0x0386);", {"accessor": 1}),
        ])

    def test_pointer(self):
        self.check([
            ("memcpy(v, s + 0xB400, 8);", {"pointer": 1}),
            ("memset(h->mem + 0x5D80, 0, 8);", {"pointer": 1}),
            ("obPutW(ram + i + 0x1B5B, 1);", {"pointer": 1}),
            ("unsigned char* t = s + 0x9890; memset(t + 0x1D00, 0, 8);", {"pointer": 2}),
            ("memcpy(v, s + (i ? 0xB400 : 0xB600), 8);", {"pointer": 1}),
            ("obPutW(ram + ((0x0283 + i) & 0xFFFF), 1);", {"pointer": 1}),
            ("t = ram + 0x10000 + 0x9000 + 32 * i;", {"pointer": 1}),
            ("t = s + 0x10000 + (i ? 4 : 0) + 0x1508 + i * 8;", {"pointer": 1}),
        ])

    def test_what_stays_out(self):
        self.check([(line, {}) for line in (
            "s[BR_PARTY_CHAR_ID + i] = 0;",
            "s[BR_CGRAM_LIVE + 0x100 + i] = 0;",
            "memcpy(v, s + BR_CGRAM_LIVE + 0x100, 8);",
            "i = rd16(s, BR_SOUND_CMD);",
            "w8(m, WRAM_AT(FV_OBJ_IP) + i, 0);",
            "static uint8_t img[0x10000];",
            "s[i & 0xFFFF] = 0x1D2A;",
            "s[0x10000 + i] = 0;",
            "if (a >= 0x7E0000 && a < 0x7F0200) i = a - 0x7F0200;",
            "enum { NAME = 0x7E1B00, OTHER = 0x1B00 };",
            "i = pw(rom, 0x26FA) + pw(h->rom, 0x26FA);",
            "sr[0x1FE1] = h->sram[0x1FF0 + i];",
            "g_fieldVram[0x7000 + i] = 0;",
            "i = h->rom[0x26FA + i];",
            "i = i + 0x0386 | 0x0400;",
            "i = rom[i * 0x100] + romByte(rom, 0x26FA);",
            "s[0x10 + i] = 0;",
            "i = i + 0x1B00;",
        )])


def hidden(line):
    src = "static void f(uint8_t* s, const uint8_t* sh, const uint8_t* rom, int i) {\n" + line + "\n}\n"
    found = layer_check.hidden_offsets(src, {"mem"})
    return found["beside"], found["bank"], found["low"]


class HiddenOffsets(unittest.TestCase):
    def test_hidden(self):
        for line, want in [
            ("s[BR_HP_CUR + 1] = 0;", (1, 0, 0)),
            ("s[BR_CHAR_SHEET + 0x29 + i * 0x50] = 0;", (1, 0, 0)),
            ("s[BR_HP_CUR + 2 * i] = 0;", (0, 0, 0)),              # a stride
            ("s[BR_HP_CUR + i] = CT_WIDE + 1;", (0, 0, 0)),        # a constant's sum, no byte
            ("s[0x7C] = s[i + 1];", (0, 0, 2)),
            ("i = sh[0x29] + h->mem[0x1B];", (0, 0, 2)),
            ("i = sh[2] + sh[i];", (0, 0, 0)),                     # an answer's or an operand's byte
            ("i = rom[0x29];", (0, 0, 0)),                         # the cartridge
            ("s[0x1D2A] = 0;", (0, 0, 0)),                         # a raw offset: counted there
            ("s[2 * i] = 0;", (0, 0, 0)),
            ("i = s[FIELD_COPY(FR_CAMERA)];", (0, 0, 0)),
            ("i = s[B7_IMAGE(B7_HDMA_TM) + 1];", (0, 1, 0)),     # the second bank's
            ("i = s[B7_IMAGE(B7_HDMA_TM) + 0xE0 + i] + s[FIELD_COPY(FR_CAMERA) + 1];", (0, 2, 0)),
            ("i = s[B7_IMAGE(B7_HDMA_TM) + 2 * i];", (0, 0, 0)),
            ("i = ram8(s, BR_HP_CUR) + 1;", (0, 0, 0)),         # a value and one
        ]:
            with self.subTest(line=line):
                self.assertEqual(hidden(line), want)


if __name__ == "__main__":
    unittest.main()
