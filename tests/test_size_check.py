#!/usr/bin/env python3
"""What tools/size_check.py takes for a function and for a shared variable."""
import importlib.util
import unittest
from pathlib import Path

PATH = Path(__file__).resolve().parent.parent / "tools" / "size_check.py"
SPEC = importlib.util.spec_from_file_location("size_check", PATH)
size_check = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(size_check)


class SizeCheck(unittest.TestCase):
    def test_functions(self):
        src = ('int proto(void);\nstatic int f(int a) {   // {\n  return "}"[a];\n}\n#define M(x) do { \\\n  x; } while (0)\n'
               'int g(void)\n{\n  if (a) { b; }\n}\nint h(void) { return 2; }\n')
        self.assertEqual(size_check.functions(src), [('f', 3), ('g', 4), ('h', 1)])

    def test_shared(self):
        src = 'extern int a, b[4];\nextern const char* c;   // extern int no;\nextern int f(int x);\nint g(void);\n'
        self.assertEqual(size_check.shared(src), 3)


if __name__ == '__main__':
    unittest.main()
