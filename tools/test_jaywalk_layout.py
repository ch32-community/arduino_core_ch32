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
            for method, origin in [('uf2', 0x4000), ('swdMethod', 0), ('ispMethod', 0)]:
                with self.subTest(method=method):
                    build = Path(core['sketchbook'], 'build', method)
                    fqbn = 'local:ch32v:adafruit_jaywalk'
                    if method != 'uf2':  # Also check that TinyUF2 is the default.
                        fqbn += ':upload_method=' + method
                    command = [core['cli'], 'compile', *core['compile_options'], '--fqbn']
                    subprocess.run([*command, fqbn, '--build-path', build, sketch],
                                   env=env, check=True)
                    elf = (build / 'SimpleSerialRead.ino.elf').read_bytes()
                    self.assertEqual(elf[:6], b'\x7fELF\x01\x01')  # 32-bit, little-endian
                    self.assertEqual(struct.unpack_from('<I', elf, 24)[0], origin)  # e_entry
                    uf2 = build / 'SimpleSerialRead.ino.uf2'
                    if method == 'uf2':
                        binary = (build / 'SimpleSerialRead.ino.bin').read_bytes()
                        self.check_uf2(uf2.read_bytes(), binary, origin)
                        self.check_fast_flash(core['nm'], build, origin, lto=False)
                        lto_build = build.with_name('uf2-lto')
                        subprocess.run([*command, fqbn + ':opt=oslto', '--build-path', lto_build,
                                        sketch], env=env, check=True)
                        self.check_fast_flash(core['nm'], lto_build, origin, lto=True)
                    else:
                        self.assertFalse(uf2.exists())

    def check_uf2(self, image, binary, origin):
        self.assertGreater(len(binary), 0)
        self.assertLessEqual(len(binary), 208 * 1024)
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

    def check_fast_flash(self, nm, build, origin, lto):
        # The CH32V203G6 has 32 KiB of fast flash, shared with the bootloader.
        required = {'USB_LP_CAN1_RX0_IRQHandler', 'USB_HP_CAN1_TX_IRQHandler',
                    'dcd_event_handler', 'tu_fifo_read_n_access_mode',
                    'tu_fifo_write_n_access_mode', 'btable_set_rx_bufsize',
                    'dcd_transmit_packet', 'edpt_xfer', 'usbd_edpt_xfer',
                    'tud_control_xfer', 'tud_task_ext'}
        # LTO can inline these into the IRQ handler and endpoint helpers.
        inlined = {'dcd_int_handler', 'dcd_edpt_xfer'}
        checked = required | inlined | {'usbd_int_set', 'tu_hwfifo_read', 'tu_hwfifo_write',
                                        'data_stage_xact', 'tud_control_status'}
        if not lto:
            required.update(inlined)
        symbols = subprocess.check_output(
            [nm, '--defined-only', '-S', build / 'SimpleSerialRead.ino.elf'], text=True)
        found = set()
        for line in symbols.splitlines():
            fields = line.split()
            if len(fields) != 4:
                continue
            address, size, kind, symbol = fields
            name = symbol.partition('.')[0]  # Include .isra and .constprop clones.
            if kind not in 'TtWw' or name not in checked:
                continue
            start = int(address, 16)
            end = start + int(size, 16)
            with self.subTest(build=build.name, symbol=symbol):
                self.assertGreaterEqual(start, origin)
                self.assertLessEqual(end, 0x8000, f'{symbol} ends at {end:#x}')
            found.add(name)
        self.assertFalse(required - found, f'{build.name} missing USB symbols: {required - found}')


if __name__ == '__main__':
    unittest.main()
