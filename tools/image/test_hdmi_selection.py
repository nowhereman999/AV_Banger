import runpy
from pathlib import Path
import tempfile
import unittest

select = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'deploy/image/files/avb-launch'))['hdmi_pcm']

class SelectionTests(unittest.TestCase):
    def check(self, cards, expected):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for number, ident, eld in cards:
                card = root / ('card' + str(number)); card.mkdir()
                (card / 'id').write_text(ident)
                if eld is not None:
                    (card / 'eld#0').write_text(eld)
            self.assertEqual(select(root), expected)
    def test_pi3(self):
        self.check([(0, 'vc4hdmi', 'sad_count 1')], 'hdmi:CARD=vc4hdmi,DEV=0')
    def test_pi4_first(self):
        self.check([(0, 'Headphones', None), (1, 'vc4hdmi0', 'sad_count 1'), (2, 'vc4hdmi1', 'sad_count 0')], 'hdmi:CARD=vc4hdmi0,DEV=0')
    def test_second_connector_and_reordered_cards(self):
        self.check([(9, 'vc4hdmi0', 'sad_count 0'), (3, 'vc4hdmi1', 'sad_count 1')], 'hdmi:CARD=vc4hdmi1,DEV=0')
    def test_both_connected(self):
        self.check([(2, 'vc4hdmi1', 'sad_count 1'), (3, 'vc4hdmi0', 'sad_count 1')], 'hdmi:CARD=vc4hdmi0,DEV=0')
    def test_display_off(self):
        self.check([(1, 'vc4hdmi0', 'sad_count 0')], 'hdmi:CARD=vc4hdmi0,DEV=0')
    def test_bad_eld(self):
        self.check([(1, 'vc4hdmi0', 'sad_count broken')], 'hdmi:CARD=vc4hdmi0,DEV=0')
    def test_no_hdmi(self):
        self.check([(0, 'Headphones', None)], None)

class AnalogueTests(unittest.TestCase):
    def test_stable_headphones_and_absent_jack(self):
        analogue=runpy.run_path(str(Path(__file__).resolve().parents[2] / 'deploy/image/files/avb-launch'))['analogue_pcm']
        with tempfile.TemporaryDirectory() as d:
            root=Path(d); card=root/'card0'; card.mkdir(); (card/'id').write_text('vc4hdmi0')
            self.assertEqual(analogue(root),'null')
            card=root/'card7'; card.mkdir(); (card/'id').write_text('Headphones')
            self.assertEqual(analogue(root),'plughw:CARD=Headphones,DEV=0')

if __name__ == '__main__': unittest.main()
