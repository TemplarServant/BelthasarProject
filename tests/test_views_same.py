#!/usr/bin/env python3
"""What tools/views_same.py must see, and what it must take for the same code.

Run with python3 -m unittest discover -s tests. Reads no source of the game but the views' own headers, and no ROM.
"""

import importlib.util
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
SPEC = importlib.util.spec_from_file_location("views_same", ROOT / "tools" / "views_same.py")
views_same = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(views_same)

HEADS = {"src/core/state/" + p.name: p.read_text(encoding="utf-8") for p in (ROOT / "src" / "core" / "state").glob("*.h")}
RAM = {"src/core/battle/battle_ram.h": "enum {\n  BR_PARTY_CHAR_ID = 0x2980,\n  BR_CHAR_SHEET = 0x2600,   // the sheets\n  BR_GOLD = 0x2C53,\n};\n"
                                       "typedef struct Host { const uint8_t* mem; int who; } Host;\n"}
SHEET = "const uint8_t* sh = m + BR_CHAR_SHEET + (size_t)(c & 7) * 0x50; "
VIEW = "const CtCharSheet* sh = ctSheetC(m, c & 7); "
HEAD = "void f(const Host* h, uint8_t* m, int c, int v, int* out) { "


def judge(before, after, heads=None, file_before="", file_after=""):
    """'same' or 'differ' for one function's body before and after."""
    old = dict(HEADS, **RAM, **{"src/a.c": file_before + HEAD + before + " }\n"})
    new = dict(heads or HEADS, **RAM, **{"src/a.c": file_after + HEAD + after + " }\n"})
    n, lines, _ = views_same.compare(old, new)
    bad = n["differ"] + n["unread"] + n["gone"] + n["decls_differ"]
    return ("differ" if bad else "same"), lines


class ViewsSame(unittest.TestCase):
    def check(self, want, cases):
        for before, after in cases:
            with self.subTest(before=before, after=after):
                got, lines = judge(before, after)
                self.assertEqual(got, want, "\n".join(lines))

    def test_the_same_bytes(self):
        self.check("same", [
            (SHEET + "*out = sh[0x29];", VIEW + "*out = sh->weapon;"),
            ("*out = m[BR_CHAR_SHEET + 0x29 + c * 0x50];", "*out = ctSheetC(m, c)->weapon;"),
            ("*out = m[0x2629 + 80 * c];", "*out = ctSheetC(m, c)->weapon;"),
            ("*out = h->mem[BR_CHAR_SHEET + (size_t)c * 0x50 + 0x2A];", "*out = ctSheetC(h->mem, c)->accessory;"),
            (SHEET + "*out = sh[3] | (sh[4] << 8);", VIEW + "*out = ct16(&sh->hp);"),
            (SHEET + "*out = (sh[4] << 8) | sh[3];", "*out = ct16(&ctSheetC(m, c & 7)->hp);"),
            (SHEET + "*out = sh[3] + (sh[4] << 8);", VIEW + "*out = ct16(&sh->hp);"),
            (SHEET + "*out = (uint16_t)(sh[3] | sh[4] << 8);", VIEW + "*out = ct16(&sh->hp);"),
            (SHEET + "*out = (int16_t)(sh[3] | sh[4] << 8);", VIEW + "*out = ct16s(&sh->hp);"),
            (SHEET + "*out = sh[0x13] | (sh[0x14] << 8) | (sh[0x15] << 16);", VIEW + "*out = ct24(&sh->xp);"),
            (SHEET + "for (int i = 0; i < 7; i++) out[i] = sh[0x36 + i];", VIEW + "for (int i = 0; i < CT_STATS; i++) out[i] = sh->statNow[i];"),
            ("uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; sh[3] = (uint8_t)(v & 0xFF); sh[4] = (uint8_t)(v >> 8);",
             "ct16Set(&ctSheet(m, c)->hp, v);"),
            ("uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; if (v) { sh[3] = (uint8_t)v; sh[4] = (uint8_t)(v >> 8); }",
             "CtCharSheet* sh = ctSheet(m, c); if (v) ct16Set(&sh->hp, v);"),
            ("m[BR_CHAR_SHEET + c * 0x50 + 0x12]++;", "ctSheet(m, c)->level++;"),
            (SHEET + "const uint8_t* was = sh + 0x36; *out = was[7];", VIEW + "*out = sh->attack;"),
            ("int a = BR_CHAR_SHEET + c * 0x50; *out = m[a + 0x29];", "*out = ctSheetC(m, c)->weapon;"),
            ("uint8_t sh[0x50]; memcpy(sh, m + BR_CHAR_SHEET, 0x50); *out = sh[0x12];",
             "CtCharSheet sh; memcpy(&sh, ctSheetC(m, 0), sizeof sh); *out = sh.level;"),
        ])

    def test_planted_faults(self):
        self.check("differ", [
            (SHEET + "*out = sh[0x29];", VIEW + "*out = sh->armor;"),                                  # another field
            (SHEET + "*out = sh[3] | (sh[4] << 8);", VIEW + "*out = ct16(&sh->hpMax);"),                # +3F for +03
            (SHEET + "*out = sh[5] | (sh[6] << 8);", VIEW + "*out = ct16(&sh->hpMax);"),                # +3F for +05, the plan's own trap
            (SHEET + "*out = sh[4] | (sh[3] << 8);", VIEW + "*out = ct16(&sh->hp);"),                   # the halves swapped
            (SHEET + "*out = sh[3] | (sh[4] << 8);", VIEW + "*out = sh->hp.lo;"),                       # a half lost
            (SHEET + "*out = sh[3];", VIEW + "*out = ct16(&sh->hp);"),                                  # a half gained
            (SHEET + "*out = sh[3] | (sh[4] << 8);", VIEW + "*out = ct16s(&sh->hp);"),                  # a sign
            (SHEET + "*out = sh[0x29];", "const CtCharSheet* sh = ctSheetC(m, c); *out = sh->weapon;"),  # the mask lost
            (SHEET + "*out = sh[0x29] & 0x7F;", VIEW + "*out = sh->weapon;"),
            (SHEET + "*out = sh[0x29];", VIEW + "*out = sh->weapon + 1;"),
            (SHEET + "*out = sh[0x29];", "const CtCharSheet* sh = ctSheetC(h->mem, c & 7); *out = sh->weapon;"),   # another memory
            ("*out = m[BR_CHAR_SHEET + c * 0x50 + 0x29];", "*out = ctSheetC(m, v)->weapon;"),           # another character
            ("*out = m[BR_CHAR_SHEET + (uint8_t)c * 0x50 + 0x29];", "*out = ctSheetC(m, c)->weapon;"),   # a cast that cuts
            (SHEET + "out[0] = sh[0x36 + v];", VIEW + "out[0] = sh->stat[v];"),
            ("uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; sh[3] = (uint8_t)v; sh[4] = (uint8_t)(v >> 8);",
             "ct16Set(&ctSheet(m, c)->hp, v + 1);"),
            ("uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; sh[3] = (uint8_t)v;", "ct16Set(&ctSheet(m, c)->hp, v);"),
            ("uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; sh[4] = (uint8_t)(v >> 8); sh[3] = (uint8_t)v;",
             "ct16Set(&ctSheet(m, c)->hp, v);"),                                                      # the order of two stores
            # the second store reads what the first has written: not the one sum the new line makes
            ("uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; sh[3] = (uint8_t)((sh[3] | sh[4] << 8) + 1); sh[4] = (uint8_t)(((sh[3] | sh[4] << 8) + 1) >> 8);",
             "CtCharSheet* sh = ctSheet(m, c); ct16Set(&sh->hp, ct16(&sh->hp) + 1);"),
            # a pointer worked out before its character changes is not one worked out after
            ("const uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; c++; *out = sh[0x29];", "c++; *out = ctSheetC(m, c)->weapon;"),
            ("const uint8_t* sh = m + BR_CHAR_SHEET + c * 0x50; g(&c); *out = sh[0x29];", "g(&c); *out = ctSheetC(m, c)->weapon;"),
            ("const uint8_t* sh = m + BR_CHAR_SHEET + h->who * 0x50; g(h); *out = sh[0x29];", "g(h); *out = ctSheetC(m, h->who)->weapon;"),
            ("int a = m[BR_CHAR_SHEET + 3]; m[BR_CHAR_SHEET + 3] = 0; *out = a;", "ctSheet(m, 0)->hp.lo = 0; *out = ctSheet(m, 0)->hp.lo;"),
            ("g(1); g(2);", "g(2); g(1);"),
            ("if (c) g(1); g(2);", "if (c) { g(1); g(2); }"),
            ("g(c);", "g(c); g(c);"),
            ("*out = m[c];", "*out = m[c & 0xFF];"),
            ("int* w = out; w[1] = m[2];", "int* w = out; w[2] = m[2];"),
        ])

    def test_a_layout_that_moves(self):
        moved = dict(HEADS)
        moved["src/core/state/party.h"] = moved["src/core/state/party.h"].replace("helm, armor, weapon", "helm, weapon, armor")
        for body in ("*out = ctSheetC(m, c)->weapon;", VIEW + "*out = sh->weapon;"):
            self.assertEqual(judge(body, body, moved)[0], "differ")
        self.assertEqual(judge("*out = ctSheetC(m, c)->weapon;", "*out = ctSheetC(m, c)->weapon;")[0], "same")

    def test_names_and_helpers(self):
        rd = "static int rd16(const uint8_t* p, int a) { return p[a] | (p[a + 1] << 8); }\n"
        cut = "static uint8_t rd16(const uint8_t* p, int a) { return p[a] | (p[a + 1] << 8); }\n"
        call, view = "*out = rd16(m, BR_CHAR_SHEET + c * 0x50 + 3);", "*out = ct16(&ctSheetC(m, c)->hp);"
        self.assertEqual(judge(call, view, None, rd, "")[0], "same")          # a helper gone, read where it was called
        self.assertEqual(judge(call, view, None, cut, "")[0], "differ")       # ...one that gives back a byte of the word
        table = "static const uint8_t T[2] = { %s, 3 };\n"
        self.assertEqual(judge("*out = T[c];", "*out = T[c];", None, table % "0x29", table % "offsetof(CtCharSheet, weapon)")[0], "same")
        self.assertEqual(judge("*out = T[c];", "*out = T[c];", None, table % "0x29", table % "offsetof(CtCharSheet, armor)")[0], "differ")
        macro = "#define PLACE(x) (STEP * (x))\n#define STEP %d\n"
        self.assertEqual(judge("*out = m[PLACE(c)];", "*out = m[PLACE(c)];", None, macro % 2, macro % 3)[0], "differ")
        unknown = "#define MANY(...) g(__VA_ARGS__%s)\n"
        self.assertEqual(judge("MANY(c);", "MANY(c);", None, unknown % "", unknown % " + 1")[0], "differ")

    def test_a_file_has_its_own_variables(self):
        on, tab = "static int s_on = %d;\n", "static const uint8_t T[2] = { %d, 3 };\n"
        use = "int %s(void) { return 0; }\n"

        def judged(before, after):
            trees = [dict(HEADS, **RAM, **{"src/%s.c" % f: t + use % f for f, t in zip("abc", files)}) for files in (before, after)]
            return "differ" if views_same.compare(*trees)[0]["decls_differ"] else "same"
        for before, after in [((on % 0, on % 1), (on % 1, on % 0)),                                   # two files swap what theirs starts with
                              ((on % 0, on % 1, on % 1), (on % 0, on % 0, on % 1)),                   # one takes what another has
                              ((tab % 1, tab % 2), (tab % 2, tab % 1)),
                              ((on % 0, ""), ("", on % 1)),                                           # one that moves and changes
                              ((on % 0, on % 0), (on % 0, ""))]:                                      # one of two lost
            self.assertEqual(judged(before, after), "differ")
        for before, after in [((on % 0, on % 1), (on % 0, on % 1)), ((on % 0, tab % 1), (tab % 1, on % 0)),
                              ((on % 0 + tab % 1, ""), (tab % 1 + on % 0, "")),
                              (("extern int g;\n", "extern int g;\n"), ("", "extern int g;\n"))]:    # a second naming of another file's
            self.assertEqual(judged(before, after), "same")

    def test_what_cannot_be_read_is_said(self):
        self.assertEqual(judge("asm { nop } *out = m[1];", "asm { nop } *out = m[1];")[0], "same")
        self.assertEqual(judge("asm { nop } *out = m[1];", "asm { nop } *out = m[2];")[0], "differ")


if __name__ == "__main__":
    unittest.main()
