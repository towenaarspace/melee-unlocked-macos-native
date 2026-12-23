"""Player crash 12-22 (1.1.7): a custom disc's Young Link has a hookshot model without the tip joint. The console wrote the
tip's spin and scale to low memory; a PC build stopped the game. The tip is animated only when the model has one."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = (ROOT / 'sourceport/patches/melee-native.patch').read_text(encoding='utf-8', errors='replace')


class HookshotShortModel(unittest.TestCase):
    def test_the_tip_is_checked_before_it_is_animated(self):
        start = PATCH.index('diff --git a/src/melee/it/kinds/itlinkhookshot.c')
        section = PATCH[start:PATCH.index(chr(10) + 'diff --git ', start + 10)]
        guard = section.index('+    if (jobj->child == NULL || jobj->child->child == NULL) return 0;')
        self.assertLess(guard, section.index('jobj->child->child->rotate.z'))


if __name__ == '__main__':
    unittest.main()
