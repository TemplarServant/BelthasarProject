"""tools/modding_check.py: what counts as a definition, and what it refuses in the page."""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'tools'))
import modding_check as M   # noqa: E402

SRC = '''
#define CAP 9999
enum { FIRST = 1,
       SECOND };
static const struct { int a; } TAB[] = { { 1 } };
extern int elsewhere;
int proto(int x);
int real(int x) {
  return proto(x) + elsewhere;
}
'''


class Defines(unittest.TestCase):
    def test_definitions(self):
        for n in ('CAP', 'FIRST', 'SECOND', 'TAB', 'real'):
            self.assertTrue(M.defines(SRC, n), n)

    def test_uses_are_not(self):
        for n in ('elsewhere', 'proto', 'missing'):
            self.assertFalse(M.defines(SRC, n), n)


class Page(unittest.TestCase):
    def run_page(self, text):
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, 'src'))
            with open(os.path.join(d, 'src', 'a.c'), 'w') as f:
                f.write(SRC)
            return M.problems(text, d)

    def test_good(self):
        self.assertEqual(self.run_page('### Q\n\nEdit `real`.\n\n- Decided by: [`real`](../src/a.c)\n'), [])

    def test_bad(self):
        bad = self.run_page('### Q\n\nEdit `gone`.\n\n- The values: [`proto`](../src/a.c), [`real`](../src/b.c)\n')
        self.assertEqual(len(bad), 4, bad)


if __name__ == '__main__':
    unittest.main()
