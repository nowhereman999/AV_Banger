"""Build and run the process-shared transport test."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as folder:
    exe = Path(folder) / 'video-link'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                    'tools/test_video_link.c', 'src/video_link.c', '-o', str(exe)], cwd=root, check=True)
    subprocess.run([str(exe)], check=True)
