"""Regression tests for upload volume validation; no hardware is written."""

from contextlib import nullcontext, redirect_stderr
import io
from pathlib import Path, PureWindowsPath
import struct
import tempfile
import unittest
from unittest.mock import Mock, patch, sentinel

import upload


def mock_registry(keys):
    """Expose a small Windows registry fixture on any test host."""
    def lookup(key, name):
        if name not in key:
            raise FileNotFoundError(name)
        return key[name]

    registry = Mock(HKEY_LOCAL_MACHINE=keys)
    registry.OpenKey.side_effect = lambda key, name: nullcontext(lookup(key, name))
    registry.QueryInfoKey.side_effect = lambda key: (len(key), 0, 0)
    registry.EnumKey.side_effect = lambda key, index: list(key)[index]
    registry.QueryValueEx.side_effect = lambda key, name: (lookup(key, name), 0)
    return patch.dict('sys.modules', winreg=registry)


class UploadTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='uf2 upload test ')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.firmware = self.root / 'test firmware.bin'
        self.firmware.write_bytes(bytes(range(256)))
        self.volume = self.root / 'selected volume'
        self.volume.mkdir()
        # Use temporary directories in place of Windows volume GUID paths.
        lookup = patch.object(upload, 'windows_volume', side_effect=lambda drive: drive)
        self.lookup = lookup.start()
        self.addCleanup(lookup.stop)

    def arguments(self, volume=None):
        return ['--volume', str(volume or self.volume), '--family', '0x12345678',
                '--base', '0x4000', str(self.firmware)]

    def assert_rejected(self, volume, *extra):
        with patch.object(upload.subprocess, 'run') as converter:
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as result:
                upload.main(self.arguments(volume) + list(extra))
            self.assertNotEqual(result.exception.code, 0)
            converter.assert_not_called()
        self.assertFalse((self.volume / 'NEW.UF2').exists())

    def test_missing_volume(self):
        self.assert_rejected(self.root / 'missing')

    def test_plain_directory(self):
        self.assert_rejected(self.volume)

    def test_unmounted_directory_with_marker(self):
        (self.volume / 'INFO_UF2.TXT').write_text('UF2 Bootloader\n')
        self.assert_rejected(self.volume)

    def test_mount_without_marker(self):
        with patch.object(upload.os.path, 'ismount', return_value=True):
            self.assert_rejected(self.volume)

    def test_marker_must_be_a_file(self):
        (self.volume / 'INFO_UF2.TXT').mkdir()
        with patch.object(upload.os.path, 'ismount', return_value=True):
            self.assert_rejected(self.volume)

    @patch('ctypes.windll', create=True)
    def test_removable_drives_filters_the_windows_drive_mask(self, windll):
        kernel = windll.kernel32
        # A and Z are removable, C is fixed, and D is absent from the mask.
        kernel.GetLogicalDrives.return_value = (1 << 0) | (1 << 2) | (1 << 25)
        types = {'A:\\': 2, 'C:\\': 3, 'D:\\': 2, 'Z:\\': 2}
        kernel.GetDriveTypeW.side_effect = types.__getitem__
        self.assertEqual(list(upload.removable_drives()), [Path('A:\\'), Path('Z:\\')])
        kernel.GetLogicalDrives.assert_called_once_with()
        self.assertEqual(kernel.GetDriveTypeW.call_count, 3)

    @patch.object(upload.sys, 'platform', 'win32')
    def test_legacy_port_selects_only_matching_board(self):
        other = self.root / 'other volume'
        other.mkdir()
        (other / 'INFO_UF2.TXT').write_text('Board-ID: Other\n')
        (self.volume / 'INFO_UF2.TXT').write_text('TinyUF2\nBoard-ID: Test\n')
        drives = [self.root / 'empty slot', other, self.volume]
        self.lookup.side_effect = [None, other, self.volume]
        with patch.object(upload, 'removable_drives', return_value=drives), \
                patch.object(upload.os.path, 'ismount', return_value=True):
            args = self.arguments('UF2_Board') + ['--board-id', 'Test']
            self.assertEqual(upload.main(args), 0)
        self.assertTrue((self.volume / 'NEW.UF2').is_file())
        self.assertFalse((other / 'NEW.UF2').exists())

    @patch.object(upload.sys, 'platform', 'win32')
    def test_recovery_waits_for_info_without_a_serial_port(self):
        marker = self.volume / 'INFO_UF2.TXT'
        with patch.object(upload, 'removable_drives', return_value=[self.volume]), \
                patch.object(upload.time, 'sleep') as wait, \
                patch.object(upload.os.path, 'ismount', return_value=True):
            wait.side_effect = lambda _: marker.write_text('Board-ID: Test\n')
            args = self.arguments('UF2_Board') + ['--board-id', 'Test']
            self.assertEqual(upload.main(args), 0)
        wait.assert_called_once()
        self.assertTrue((self.volume / 'NEW.UF2').is_file())

    def test_recovery_timeout_reports_unreadable_drive(self):
        with patch.object(upload.time, 'monotonic', side_effect=[0, 11]):
            with self.assertRaisesRegex(ValueError, 'selected volume.*INFO_UF2.TXT'):
                upload.wait_for_volume('Test', lambda: [self.volume])

    @patch.object(upload.sys, 'platform', 'win32')
    def test_late_second_match_prevents_upload(self):
        other = self.root / 'still mounting'
        other.mkdir()
        (self.volume / 'INFO_UF2.TXT').write_text('Board-ID: Test\n')
        marker = other / 'INFO_UF2.TXT'
        with patch.object(upload, 'removable_drives', return_value=[self.volume, other]), \
                patch.object(upload.time, 'sleep') as wait:
            wait.side_effect = lambda _: marker.write_text('Board-ID: Test\n')
            self.assert_rejected('UF2_Board', '--board-id', 'Test')
        wait.assert_called_once()
        self.assertFalse((other / 'NEW.UF2').exists())

    @patch.object(upload.sys, 'platform', 'win32')
    def test_unreadable_second_marker_does_not_establish_uniqueness(self):
        other = self.root / 'undecodable'
        other.mkdir()
        (self.volume / 'INFO_UF2.TXT').write_text('Board-ID: Test\n')
        (other / 'INFO_UF2.TXT').write_bytes(b'Board-ID: \xff')
        with patch.object(upload, 'removable_drives', return_value=[self.volume, other]), \
                patch.object(upload.time, 'monotonic', side_effect=[0, 11]):
            self.assert_rejected('UF2_Board', '--board-id', 'Test')

    @patch.object(upload.sys, 'platform', 'win32')
    def test_reused_drive_letter_cannot_redirect_converter(self):
        letter = self.root / 'reassigned drive'
        letter.mkdir()
        (letter / 'INFO_UF2.TXT').write_text('Board-ID: Other\n')
        (self.volume / 'INFO_UF2.TXT').write_text('Board-ID: Test\n')
        self.lookup.side_effect = [self.volume]
        with patch.object(upload, 'removable_drives', return_value=[letter]), \
                patch.object(Path, 'resolve', return_value=letter):
            args = self.arguments('UF2_Board') + ['--board-id', 'Test']
            self.assertEqual(upload.main(args), 0)
        self.lookup.assert_called_once_with(letter)
        self.assertTrue((self.volume / 'NEW.UF2').is_file())
        self.assertFalse((letter / 'NEW.UF2').exists())

    @patch.object(upload.sys, 'platform', 'win32')
    def test_unresolved_volume_identity_prevents_upload(self):
        (self.volume / 'INFO_UF2.TXT').write_text('Board-ID: Test\n')
        self.lookup.side_effect = [self.volume, OSError('volume lookup failed')]
        with patch.object(upload, 'removable_drives', return_value=[self.volume, self.root]), \
                patch.object(upload.time, 'monotonic', side_effect=[0, 11]):
            self.assert_rejected('UF2_Board', '--board-id', 'Test')

    @patch.object(upload.sys, 'platform', 'win32')
    @patch.object(upload.time, 'monotonic', side_effect=[0, 11, 0])
    def test_legacy_port_rejects_missing_wrong_and_ambiguous_ids(self, _clock):
        other = self.root / 'other volume'
        other.mkdir()
        for volume in (self.volume, other):
            (volume / 'INFO_UF2.TXT').write_text('Board-ID: Test\n')
        drives = [self.volume]
        with patch.object(upload, 'removable_drives', return_value=drives), \
                patch.object(upload.os.path, 'ismount', return_value=True):
            self.assert_rejected('UF2_Board')
            self.assert_rejected('UF2_Board', '--board-id', 'Tes')
            drives.append(other)
            self.assert_rejected('UF2_Board', '--board-id', 'Test')

    @patch.object(upload.sys, 'platform', 'win32')
    def test_unrecognized_board_does_not_scan_for_serial_ports(self):
        with patch.object(upload, 'removable_drives') as scan, \
                patch.object(Path, 'resolve', return_value=self.volume):
            for width in range(1, 4):
                self.assert_rejected('COM' + '9' * width, '--board-id', 'Test')
            scan.assert_not_called()

    def test_upload_uses_only_selected_volume(self):
        other = self.root / 'other volume'
        other.mkdir()
        for volume in (self.volume, other):
            (volume / 'INFO_UF2.TXT').write_text('UF2 Bootloader\n')
        with patch.object(upload.os.path, 'ismount', return_value=True):
            self.assertEqual(upload.main(self.arguments()), 0)
        self.assertFalse((other / 'NEW.UF2').exists())
        result = (self.volume / 'NEW.UF2').read_bytes()
        self.assertEqual(len(result), 512)
        header = struct.unpack('<8I', result[:32])
        self.assertEqual(header, (0x0a324655, 0x9e5d5157, 0x2000, 0x4000,
                                  256, 0, 1, 0x12345678))
        self.assertEqual(result[32:288], self.firmware.read_bytes())

    def test_converter_failure_is_propagated(self):
        (self.volume / 'INFO_UF2.TXT').write_text('UF2 Bootloader\n')
        with patch.object(upload.os.path, 'ismount', return_value=True):
            with patch.object(upload.subprocess, 'run') as converter:
                converter.return_value.returncode = 7
                self.assertEqual(upload.main(self.arguments()), 7)

    def test_usb_serial_matches_port_and_container(self):
        device = 'VID_239A&PID_8189'
        path = rf'SYSTEM\CurrentControlSet\Enum\USB\{device}'
        first, second, missing = [f'COM{i}' for i in range(1, 4)]
        parents = {'aabb': {'ContainerID': 'one'}, 'ccdd': {'ContainerID': 'two'}}
        interfaces = {
            'stale': {'ContainerID': 'one'},  # Missing Device Parameters.
            'other': {'ContainerID': 'two', 'Device Parameters': {'PortName': second}},
            'selected': {'ContainerID': 'one', 'Device Parameters': {'PortName': first}},
        }
        with mock_registry({path: parents, path + '&MI_00': interfaces}):
            self.assertEqual(upload.usb_serial(first.lower(), device), 'AABB')
            self.assertEqual(upload.usb_serial(second, device), 'CCDD')
            with self.assertRaises(ValueError):
                upload.usb_serial(missing, device)
            parents['eeff'] = {'ContainerID': 'one'}
            with self.assertRaises(ValueError):
                upload.usb_serial(first, device)

    def test_drive_serial_reads_only_usbstor_mounts(self):
        instance = r'\??\USBSTOR#Disk&Ven_Adafruit&Prod_Jaywalk#abcd1234&0#{volume}'
        mounts = {
            r'\DosDevices\D:': instance.encode('utf-16-le'),
            r'\DosDevices\E:': instance.replace('USBSTOR', 'SCSI').encode('utf-16-le'),
            r'\DosDevices\F:': b'\xff',
        }
        with mock_registry({r'SYSTEM\MountedDevices': mounts}):
            self.assertEqual(upload.drive_serial(PureWindowsPath('D:/')), 'ABCD1234')
            for drive in ('E:/', 'F:/', 'G:/'):
                with self.subTest(drive=drive):
                    self.assertIsNone(upload.drive_serial(PureWindowsPath(drive)))

    @patch.object(upload.sys, 'platform', 'win32')
    def test_touch_waits_for_selected_board(self):
        boards = [
            ('CH32V203G6-Adafruit-DAP-UART-v1', 'VID_239A&PID_8189', '0x699b62ec', '0x4000'),
            ('Metro-CH32V407-RevA', 'VID_239A&PID_817D', '0x7b8c32a7', '0x8000'),
            ('Metro-CH32V467-RevA', 'VID_239A&PID_817F', '0x7b8c32a7', '0x8000'),
        ]
        other = self.root / 'other board'
        other.mkdir()
        for index, (board_id, usb_id, family, base) in enumerate(boards, start=1):
            with self.subTest(board=board_id):
                port = f'COM{index}'
                selected = self.root / board_id
                selected.mkdir()
                for volume in (selected, other):
                    (volume / 'INFO_UF2.TXT').write_text(f'Board-ID: {board_id}\n')
                serials = {selected: 'AABB', other: 'CCDD'}
                scans = [[other], [other, selected]]
                with patch.object(upload, 'usb_serial', return_value='AABB') as identify, \
                        patch.object(upload, 'drive_serial', side_effect=serials.get), \
                        patch.object(upload, 'removable_drives', side_effect=scans), \
                        patch.object(upload.time, 'sleep') as wait, \
                        patch.object(Path, 'resolve', return_value=other):
                    args = ['--volume', port, '--board-id', board_id, '--family', family,
                            '--base', base, str(self.firmware)]
                    self.assertEqual(upload.main(args), 0)
                identify.assert_called_once_with(port, usb_id)
                wait.assert_called_once()
                self.assertFalse((other / 'NEW.UF2').exists())
                header = struct.unpack('<8I', (selected / 'NEW.UF2').read_bytes()[:32])
                self.assertEqual((header[3], header[7]), (int(base, 16), int(family, 16)))

    def test_touch_rejects_unknown_port_without_scanning(self):
        with patch.object(upload, 'usb_serial', side_effect=FileNotFoundError), \
                patch.object(upload, 'removable_drives') as scan:
            with self.assertRaises(FileNotFoundError):
                upload.wait_for_board(sentinel.port, 'Metro-CH32V407-RevA')
            scan.assert_not_called()

    def test_touch_times_out_on_wrong_board_id(self):
        (self.volume / 'INFO_UF2.TXT').write_text('Board-ID: Metro-CH32V467-RevA\n')
        with patch.object(upload, 'usb_serial', return_value='AABB'), \
                patch.object(upload, 'drive_serial', return_value='AABB'), \
                patch.object(upload, 'removable_drives', return_value=[self.volume]), \
                patch.object(upload.time, 'monotonic', side_effect=[0, 1, 11]), \
                patch.object(upload.time, 'sleep'):
            with self.assertRaisesRegex(ValueError, 'Timed out'):
                upload.wait_for_board(sentinel.port, 'Metro-CH32V407-RevA')


if __name__ == '__main__':
    unittest.main()
