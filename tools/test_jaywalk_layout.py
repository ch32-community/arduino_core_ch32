"""Build Jaywalk's upload modes and verify the images they would write."""

import os
from pathlib import Path
import struct
import subprocess
import unittest

from build_examples import REPO_ROOT, local_core_build
from uf2.uf2conv import UF2_MAGIC_END, UF2_MAGIC_START0, UF2_MAGIC_START1


class JaywalkLayoutTest(unittest.TestCase):
    def test_upload_methods(self):
        sketch = Path(REPO_ROOT, 'ci', 'miscellaneous', 'SimpleSerialRead')
        with local_core_build() as core:
            env = dict(os.environ, ARDUINO_DIRECTORIES_USER=core['sketchbook'])
            for method, origin in [('uf2', 0x6000), ('swdMethod', 0), ('ispMethod', 0)]:
                with self.subTest(method=method):
                    build = Path(core['sketchbook'], 'build', method)
                    fqbn = 'local:ch32v:adafruit_jaywalk'
                    if method != 'uf2':  # Also check that TinyUF2 is the default.
                        fqbn += ':upload_method=' + method
                    subprocess.run([core['cli'], 'compile', '--fqbn', fqbn,
                                    *core['compile_options'], '--build-path', build, sketch],
                                   env=env, check=True)
                    elf = (build / 'SimpleSerialRead.ino.elf').read_bytes()
                    self.assertEqual(elf[:6], b'\x7fELF\x01\x01')  # 32-bit, little-endian
                    self.assertEqual(struct.unpack_from('<I', elf, 24)[0], origin)  # e_entry
                    uf2 = build / 'SimpleSerialRead.ino.uf2'
                    if method == 'uf2':
                        binary = (build / 'SimpleSerialRead.ino.bin').read_bytes()
                        self.check_uf2(uf2.read_bytes(), binary, origin)
                    else:
                        self.assertFalse(uf2.exists())

    def check_uf2(self, image, binary, origin):
        self.assertGreater(len(binary), 0)
        self.assertLessEqual(len(binary), 200 * 1024)
        blocks = (len(binary) + 255) // 256
        self.assertEqual(len(image), blocks * 512)
        for index in range(blocks):
            block = image[index * 512:(index + 1) * 512]
            offset = index * 256
            self.assertEqual(struct.unpack_from('<8I', block),
                             (UF2_MAGIC_START0, UF2_MAGIC_START1, 0x2000, origin + offset,
                              256, index, blocks, 0x699b62ec))
            self.assertEqual(block[32:288], binary[offset:offset + 256].ljust(256, b'\0'))
            self.assertEqual(struct.unpack_from('<I', block, 508)[0], UF2_MAGIC_END)


if __name__ == '__main__':
    unittest.main()
