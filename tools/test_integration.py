#!/usr/bin/env python3
"""Offline integration regressions using short synthetic MIDI/audio fixtures.

Build test_integration, then set INTEGRATION_TEST_BANK to the calibrated DLS.
STANDALONE_PLAYER optionally enables direct PCM comparison with the previously
validated standalone player. No audio device or production daemon is opened.
"""
import array
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get('INTEGRATION_TEST_BINARY', ROOT / 'test_integration'))
BANK = Path(os.environ.get('INTEGRATION_TEST_BANK', ROOT / 'soundfonts/AppleGS-vlc-compat.dls'))
STANDALONE = Path(os.environ.get('STANDALONE_PLAYER', ROOT.parents[1] / 'pi-midi-player/pi-midi-player'))


def vlq(number):
    result = [number & 127]
    while number >> 7:
        number >>= 7
        result.insert(0, (number & 127) | 128)
    return bytes(result)


def midi(path, quarters):
    # Saw lead with no effects sends isolates timing/pitch from reverb tails.
    events = [(0, b'\xff\x51\x03\x07\xa1\x20'), (0, b'\xc0\x51'),
              (0, b'\xb0\x07\x64'), (0, b'\xb0\x0b\x7f'),
              (0, b'\xb0\x5b\x00'), (0, b'\xb0\x5d\x00'),
              (0, b'\x90\x3c\x64'), (120 * quarters - 60, b'\x80\x3c\x00'),
              (60, b'\xff\x2f\x00')]
    track = b''.join(vlq(delta) + data for delta, data in events)
    path.write_bytes(b'MThd' + struct.pack('>IHHH', 6, 0, 1, 120)
                     + b'MTrk' + struct.pack('>I', len(track)) + track)


def raw_int32(path):
    result = array.array('i')
    result.frombytes(path.read_bytes())
    if sys.byteorder != 'little':
        result.byteswap()
    return result


def float_wav(path):
    data = path.read_bytes()
    assert data[:4] == b'RIFF' and data[8:12] == b'WAVE'
    offset = 12
    while offset + 8 <= len(data):
        tag, length = struct.unpack_from('<4sI', data, offset)
        offset += 8
        if tag == b'data':
            result = array.array('f')
            result.frombytes(data[offset:offset + length])
            if sys.byteorder != 'little':
                result.byteswap()
            return result
        offset += length + (length & 1)
    raise AssertionError('no WAV data')


@unittest.skipUnless(BINARY.is_file() and BANK.is_file(),
                     'Build test_integration and set INTEGRATION_TEST_BANK')
class IntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix='av_banger-offline-')
        cls.base = Path(cls.temp.name)
        (cls.base / 'songs').mkdir()
        (cls.base / 'music').mkdir()
        midi(cls.base / 'songs/01-short.mid', 2)
        midi(cls.base / 'songs/02-long.mid', 8)
        with wave.open(str(cls.base / 'music/001.wav'), 'wb') as f:
            f.setparams((2, 2, 44100, 0, 'NONE', 'not compressed'))
            samples = array.array('h')
            for i in range(4410):
                value = round(2000 * math.sin(2 * math.pi * 523.25 * i / 44100))
                samples.extend((value, value))
            if sys.byteorder != 'little':
                samples.byteswap()
            f.writeframes(samples.tobytes())

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def run_mode(self, mode='render', tempo=100, pause_at=0, change_at=0, rate=44100):
        output = self.base / f'{mode}-{tempo}-{pause_at}-{change_at}-{rate}.raw'
        env = os.environ.copy()
        env['TEST_RATE'] = str(rate)
        # Exact PCM oracle uses one synth core; parallel floating-point reduction
        # order is covered separately by the paced worker/hardware tests.
        env['AVB_MIDI_CORES'] = '1'
        result = subprocess.run([str(BINARY), mode, str(BANK), str(self.base),
                                 str(output), str(tempo), str(pause_at), str(change_at)],
                                capture_output=True, text=True, timeout=35, env=env)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        if mode == 'behavior':
            self.assertIn('BEHAVIOR TESTS PASS', result.stdout)
            return None
        info = json.loads(result.stdout.strip().splitlines()[-1])
        data = raw_int32(output)
        self.assertEqual(len(data), info['frames'] * 2)
        self.assertGreater(max(map(abs, data), default=0), 100)
        return info, data

    @unittest.skipUnless(STANDALONE.is_file(), 'Set STANDALONE_PLAYER for PCM parity')
    def test_100_percent_matches_validated_standalone(self):
        info, actual = self.run_mode()
        output = self.base / 'standalone.wav'
        result = subprocess.run([str(STANDALONE), '--bank', str(BANK), '--midi',
                                 str(self.base / 'songs/01-short.mid'), '-o', str(output)],
                                capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 0, result.stderr)
        reference = float_wav(output)
        self.assertEqual(len(actual), len(reference))
        # Float multiply in C vs Python double can differ by one integer LSB.
        error = max(abs(a - round(b * 32767)) for a, b in zip(actual, reference))
        self.assertLessEqual(error, 1)
        self.assertEqual(info['frames'], 44100)

    def test_pause_resume_preserves_exact_pcm_and_position(self):
        baseline_info, baseline = self.run_mode()
        paused_info, paused = self.run_mode(pause_at=6615)
        self.assertEqual(paused_info['frames'], baseline_info['frames'])
        self.assertEqual(paused.tobytes(), baseline.tobytes())

    def test_tempo_changes_duration_without_transposing(self):
        fast_info, fast = self.run_mode(tempo=200)
        slow_info, slow = self.run_mode(tempo=50)
        normal_info, normal = self.run_mode()
        self.assertEqual(fast_info['frames'], 22050)
        self.assertEqual(slow_info['frames'], 88200)
        self.assertEqual(normal_info['frames'], 44100)
        def pitch_period(data):
            x = list(data[4410 * 2:8820 * 2:2])
            # Local autocorrelation, C4 fundamental approximately 169 samples.
            return max(range(150, 190), key=lambda lag: sum(x[i] * x[i + lag]
                       for i in range(len(x) - 190)))
        periods = [pitch_period(x) for x in (normal, fast, slow)]
        self.assertLessEqual(max(periods) - min(periods), 1, periods)

    def test_tempo_change_applies_after_bounded_read_ahead(self):
        # Use a song longer than the queue so an ignored tempo command cannot pass.
        path = self.base / 'songs/01-short.mid'
        midi(path, 8)  # four seconds
        try:
            info, _ = self.run_mode(change_at=8820)
            # Immediate switch: 0.2 + 3.8/2 seconds. Already-rendered PCM plus
            # at most one in-flight 128-frame block may retain the old tempo.
            expected = (176400 + 8820) // 2
            self.assertGreaterEqual(info['frames'], expected - 1)
            self.assertLessEqual(info['frames'], expected + (512 * 128 + 128) // 2 + 1)
        finally:
            midi(path, 2)

    def test_loop_restarts_pristine_synth_without_transport_gap(self):
        info, actual = self.run_mode(mode='loop')
        self.assertEqual(info['frames'], 176400)
        self.assertGreaterEqual(info['loops'], 3)
        opening = actual[:88200].tobytes()
        for cycle in range(1, 4):
            self.assertEqual(opening, actual[cycle * 88200:(cycle + 1) * 88200].tobytes())

    def test_22050_output_keeps_song_duration(self):
        info, _ = self.run_mode(rate=22050)
        self.assertLessEqual(abs(info['frames'] - 22050), 1)

    def test_live_midi_bit_identical_to_song_engine(self):
        # Song schedule events fed to the LIVE path at the song's render boundaries.
        result = subprocess.run([str(BINARY), 'liveparity', str(BANK), str(self.base)],
                                capture_output=True, text=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('LIVE/SONG PARITY PASS', result.stdout)
        self.assertEqual(result.stdout.count('BIT-IDENTICAL'), 4, result.stdout)

    def test_commands_fade_cancel_and_independent_audio_buses(self):
        self.run_mode(mode='behavior')


if __name__ == '__main__':
    unittest.main(verbosity=2)
