"""Upload through the unmodified UF2 converter to one validated volume."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import time


def removable_drives():
    """Enumerate Windows removable drives without requiring WMIC."""
    import ctypes

    kernel = ctypes.windll.kernel32
    drives = kernel.GetLogicalDrives()
    for index, letter in enumerate('ABCDEFGHIJKLMNOPQRSTUVWXYZ'):
        root = letter + ':\\'
        if drives & (1 << index) and kernel.GetDriveTypeW(root) == 2:  # DRIVE_REMOVABLE
            yield Path(root)


def matches_board(volume, board_id):
    try:
        with (volume / 'INFO_UF2.TXT').open(encoding='utf-8') as info:
            for line in info:
                if line.startswith('Board-ID:'):
                    return line.partition(':')[2].strip() == board_id
    except (OSError, UnicodeError):
        pass
    return False


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--volume', required=True, help='mounted UF2 volume')
    parser.add_argument('--family', required=True, help='UF2 family ID')
    parser.add_argument('--base', required=True, help='application flash address')
    parser.add_argument('input', help='compiled BIN file')
    args = parser.parse_args(argv)

    # Only Jaywalk opts into 1200-baud reset. Verify its USB serial and
    # TinyUF2 Board-ID before using any drive for the selected COM port.
    if (sys.platform == 'win32' and args.family.lower() == '0x699b62ec' and
            args.base.lower() == '0x6000' and re.fullmatch(r'COM[1-9][0-9]*', args.volume, re.I)):
        try:
            args.volume = wait_for_jaywalk(args.volume)
        except (OSError, ValueError) as error:
            parser.error(f'{error}. Double-click RESET and select the mounted drive.')

    volume_name = args.volume
    if os.name == 'nt':
        drive, tail = os.path.splitdrive(volume_name)
        if drive and not tail:
            # Arduino accepts D: as a port; use its root, not its current folder.
            volume_name += os.sep
    try:
        volume = Path(volume_name).resolve()
        if not os.path.ismount(volume) or not (volume / 'INFO_UF2.TXT').is_file():
            parser.error(f'Not a mounted UF2 volume: {volume}. Enter the bootloader '
                         'and select its mounted volume.')
    except OSError as error:
        parser.error(f'Cannot access UF2 volume: {error}')

    # Conversion-only mode writes exclusively to the explicitly selected volume.
    return subprocess.run([
        sys.executable, '-I', str(Path(__file__).with_name('uf2conv.py')),
        '-c', '-f', args.family, '-b', args.base,
        '-o', str(volume / 'NEW.UF2'), args.input,
    ]).returncode


JAYWALK_ID = 'CH32V203G6-Adafruit-DAP-UART-v1'


def jaywalk_serial(port):
    """Find the USB parent of a Jaywalk CDC port, even after Arduino closed it."""
    import winreg

    # Windows retains the CDC interface and its parent under the same ContainerID
    # while the board re-enumerates. No second port open or pyserial is needed.
    device = r'SYSTEM\CurrentControlSet\Enum\USB\VID_239A&PID_8189'

    def instances(suffix):
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, device + suffix) as root:
            for index in range(winreg.QueryInfoKey(root)[0]):
                name = winreg.EnumKey(root, index)
                try:
                    with winreg.OpenKey(root, name) as key:
                        container = winreg.QueryValueEx(key, 'ContainerID')[0]
                        if suffix:
                            with winreg.OpenKey(key, 'Device Parameters') as params:
                                name = winreg.QueryValueEx(params, 'PortName')[0]
                        yield name.upper(), container
                except FileNotFoundError:
                    continue

    containers = {cid for name, cid in instances('&MI_00') if name == port.upper()}
    serials = [uid for uid, cid in instances('') if cid in containers]
    if len(serials) != 1:
        raise ValueError(f'Cannot identify a unique Jaywalk on {port}')
    return serials[0]


def drive_serial(volume):
    """Read the USBSTOR instance ID for a drive letter without opening the disk."""
    import winreg

    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SYSTEM\MountedDevices') as mounts:
            data = winreg.QueryValueEx(mounts, '\\DosDevices\\' + volume.drive)[0]
        match = re.search(r'USBSTOR#[^#]+#([0-9A-F]+)&\d+#', data.decode('utf-16-le'), re.I)
        if match:
            return match.group(1).upper()
    except (OSError, UnicodeError):
        pass
    return None


def wait_for_jaywalk(port):
    serial = jaywalk_serial(port)
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        matches = [drive for drive in removable_drives()
                   if drive_serial(drive) == serial and matches_board(drive, JAYWALK_ID)]
        if len(matches) == 1:
            return str(matches[0])
        if matches:
            raise ValueError(f'Multiple DAPBOOT drives match {port}')
        time.sleep(0.2)
    raise ValueError(f'Timed out waiting for DAPBOOT on {port}')


if __name__ == '__main__':
    sys.exit(main())
