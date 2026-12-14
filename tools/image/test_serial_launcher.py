"""Check the appliance launcher preserves daemon hotplug and explicit port choices."""
import os
from pathlib import Path
import runpy
import unittest
from unittest.mock import patch

launch = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'deploy/image/files/avb-launch'))['main']


class SerialLauncherTests(unittest.TestCase):
    def test_usb_wait_does_not_pin_first_port(self):
        for first, explicit in [('/dev/ttyUSB0', None), ('/dev/serial/by-id/pl2303', None),
                                ('/dev/ttyUSB1', '/dev/ttyUSB1')]:
            with self.subTest(first=first, explicit=explicit), patch.dict(os.environ, {}, clear=True), \
                    patch('glob.glob', side_effect=[[], [], [], [first]]), \
                    patch('time.sleep') as sleep, patch('os.execv') as execute, \
                    patch.dict(launch.__globals__, hdmi_pcm=lambda: 'test', analogue_pcm=lambda: 'null'):
                if explicit:
                    os.environ['AVB_SERIAL'] = explicit
                launch()
                sleep.assert_called_once_with(1)
                execute.assert_called_once()
                args = execute.call_args.args[1]
                self.assertEqual(args[args.index('-d') + 1], 'auto')
                self.assertEqual(os.environ.get('AVB_SERIAL'), explicit)


if __name__ == '__main__':
    unittest.main()
