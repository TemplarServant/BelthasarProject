"""The cartridge's kept runs are keyed by what changes the run, never by where the cache is or how large it may grow."""
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'tools'))
import playthrough as P  # noqa: E402


class CartKeyEnv(unittest.TestCase):
    def key(self, **env):
        rule, P.RULE = P.RULE, dict({k: v for k, v in P.RULE.items() if not k.startswith(('CT_ORACLE', 'PEEK_'))}, CT_ORACLE_LOGICAL='1', **env)
        try:
            return P._cart_key_under('tape', self.state, [(0, 10)], '', 'x')
        finally:
            P.RULE = rule

    def setUp(self):
        f = tempfile.NamedTemporaryFile(delete=False)
        f.write(b'state')
        f.close()
        self.state = f.name
        self.addCleanup(os.remove, f.name)

    def test_cache_settings_are_no_part_of_it(self):
        self.assertEqual(self.key(), self.key(CT_ORACLE_CACHE='x', CT_ORACLE_CACHE_GB='40', CT_ORACLE_CACHE_ALIAS='a|b', CT_ORACLE_VERIFY='1'))

    def test_the_rule_is(self):
        self.assertNotEqual(self.key(), self.key(CT_ORACLE_IFAST='0'))
        self.assertNotEqual(self.key(), self.key(PEEK_POKE='1'))


if __name__ == '__main__':
    unittest.main()
