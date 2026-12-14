#!/usr/bin/env python3
"""Normalize this exact Apple DLS bank's legacy sustain units for FluidSynth.

Apple's bank stores static EG sustain levels as integer 0..1000, while the
native FluidSynth DLS loader expects 16.16 values. Apple's EG1 levels describe
linear amplitude; FluidSynth maps its DLS level across a 96-dB attenuation
range. Remap EG1 into that domain, and convert EG2's percentage to 16.16.
Only these connection-block scale fields are changed. Sample data, tuning,
all other articulations, and RIFF lengths remain byte-identical. This is not
an SF2 conversion. The EG1 mapping is calibrated for FluidSynth 2.6.2.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import struct

EXPECTED_SHA256 = '739d277474bddeb120372625b70c83c653faaee44de26c3191848cc6c64bfb74'


def normalize(source, destination):
    source, destination = Path(source), Path(destination)
    if source.resolve() == destination.resolve():
        raise ValueError('source and destination must be different; original bank is read-only')
    if destination.exists() and source.samefile(destination):
        raise ValueError('destination aliases original bank')
    original = source.read_bytes()
    digest = hashlib.sha256(original).hexdigest()
    if digest != EXPECTED_SHA256:
        raise ValueError(f'unsupported bank SHA-256 {digest}; expected {EXPECTED_SHA256}')
    if original[:4] != b'RIFF' or original[8:12] != b'DLS ':
        raise ValueError('not a DLS RIFF file')
    data = bytearray(original)
    modifications = []
    sustain_records = 0

    def chunks(start, end):
        nonlocal sustain_records
        pos = start
        while pos < end:
            if pos + 8 > end:
                raise ValueError('truncated RIFF chunk header')
            tag, size = struct.unpack_from('<4sI', data, pos)
            body, stop = pos + 8, pos + 8 + size
            if stop > end:
                raise ValueError('RIFF chunk exceeds parent')
            if tag in (b'RIFF', b'LIST'):
                if size < 4:
                    raise ValueError('invalid RIFF container')
                chunks(body + 4, stop)
            elif tag in (b'art1', b'art2'):
                if size < 8:
                    raise ValueError('truncated articulation header')
                header, count = struct.unpack_from('<II', data, body)
                if header < 8 or header + 12 * count > size:
                    raise ValueError('invalid articulation size')
                for i in range(count):
                    off = body + header + i * 12
                    src, control, target, transform, scale = struct.unpack_from('<HHHHi', data, off)
                    if src == 0 and control == 0 and transform == 0 and target in (0x20a, 0x30e):
                        sustain_records += 1
                        if not 0 <= scale <= 1000:
                            raise ValueError(f'unexpected legacy sustain level at {off}: {scale}')
                        if scale:
                            if target == 0x20a:
                                attenuation_cb = -200 * math.log10(scale / 1000)
                                level = max(0, 1000 * (1 - attenuation_cb / 960))
                                converted = round(level * 65536)
                            else:
                                converted = scale * 65536
                            struct.pack_into('<i', data, off + 8, converted)
                            modifications.append({'offset': off + 8, 'target': target,
                                                  'old_scale': scale, 'new_scale': converted})
            pos = stop + (size & 1)
        if pos != end:
            raise ValueError('invalid RIFF alignment')

    chunks(0, len(data))
    if sustain_records != 1522 or len(modifications) != 945:
        raise ValueError(f'unexpected sustain record count {sustain_records}')
    # Verify that every changed byte is inside one approved four-byte field.
    allowed = {m['offset'] + i for m in modifications for i in range(4)}
    if any(a != b and i not in allowed for i, (a, b) in enumerate(zip(original, data))):
        raise AssertionError('unexpected modification outside sustain scale fields')
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(data)
    return {'source': str(source), 'destination': str(destination),
            'source_sha256': digest, 'output_sha256': hashlib.sha256(data).hexdigest(),
            'bytes': len(data), 'sustain_records': sustain_records,
            'modified_scale_count': len(modifications), 'modifications': modifications}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    parser.add_argument('--report', type=Path)
    args = parser.parse_args()
    try:
        if args.report:
            for protected in (args.source, args.destination):
                if args.report.resolve() == protected.resolve() or (
                    args.report.exists() and protected.exists() and args.report.samefile(protected)
                ):
                    raise ValueError('report path must not alias either sound bank')
        report = normalize(args.source, args.destination)
    except (OSError, ValueError) as exc:
        parser.exit(1, f'normalize_apple_dls: {exc}\n')
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2) + '\n')
    print(f"Normalized {report['modified_scale_count']} sustain fields; samples unchanged.")
    print(f"SHA-256: {report['output_sha256']}")


if __name__ == '__main__':
    main()
