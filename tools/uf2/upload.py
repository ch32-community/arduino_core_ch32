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


def windows_volume(drive):
    """Bind the marker read and converter output to the same Windows volume."""
    import ctypes

    name = ctypes.create_unicode_buffer(64)
    if not ctypes.windll.kernel32.GetVolumeNameForVolumeMountPointW(
            str(drive), name, len(name)):
        raise ctypes.WinError()
    try:
        os.stat(name.value)
    except OSError as error:
        if error.winerror == 21:  # ERROR_NOT_READY on an empty card reader
            return None
        raise
    return Path(name.value)


def wait_for_volume(board_id, drives):
    """Windows can list a drive before INFO_UF2.TXT is readable."""
    deadline = time.monotonic() + 10
    while True:
        matches = []
        details = []
        pending = False
        for drive in drives():
            try:
                volume = windows_volume(drive)
                if volume is None:
                    continue
                with (volume / 'INFO_UF2.TXT').open(encoding='utf-8') as info:
                    found = next((line.partition(':')[2].strip() for line in info
                                  if line.startswith('Board-ID:')), None)
            except (OSError, UnicodeError) as error:
                pending = True
                details.append(f'{drive} {error}')
                continue
            if found == board_id:
                matches.append(volume)
            else:
                if not found:
                    pending = True
                details.append(f'{drive} Board-ID {found or "missing"}')
        if len(matches) > 1:
            raise ValueError(f'Multiple drives match {board_id}. Connect only one matching board')
        if matches and not pending:
            return matches[0]
        if time.monotonic() >= deadline:
            reason = '; '.join(details) or 'no candidate drives detected'
            raise ValueError(f'Timed out waiting for a unique {board_id}. Checked: {reason}. '
                             'Select the intended drive explicitly')
        time.sleep(0.2)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--volume', required=True, help='mounted UF2 volume')
    parser.add_argument('--board-id', help='TinyUF2 Board-ID for the Windows UF2_Board port')
    parser.add_argument('--family', required=True, help='UF2 family ID')
    parser.add_argument('--base', required=True, help='application flash address')
    parser.add_argument('input', help='compiled BIN file')
    args = parser.parse_args(argv)

    # Keep discovered GUID paths intact. resolve() can restore a drive letter.
    volume_name = args.volume
    if sys.platform == 'win32' and re.fullmatch(r'COM[1-9][0-9]*', volume_name, re.I):
        if args.board_id not in USB_DEVICES:
            parser.error('Select a supported TinyUF2 board or specify its mounted drive.')
        try:
            volume = wait_for_board(volume_name, args.board_id)
        except (OSError, ValueError) as error:
            parser.error(f'{error}. Double-click RESET and select the mounted drive.')
    elif sys.platform == 'win32' and volume_name == 'UF2_Board':
        # The UF2_Board port supplies neither a serial port nor a drive letter.
        if not args.board_id:
            parser.error('UF2_Board requires a TinyUF2 Board-ID')
        try:
            volume = wait_for_volume(args.board_id, removable_drives)
        except ValueError as error:
            parser.error(f'{error}. Double-click RESET to enter the bootloader.')
    else:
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


# The two Metros share a UF2 family, but have different CDC and bootloader IDs.
USB_DEVICES = {
    'CH32V203G6-Adafruit-DAP-UART-v1': 'VID_239A&PID_8189',
    'Metro-CH32V407-RevA': 'VID_239A&PID_817D',
    'Metro-CH32V467-RevA': 'VID_239A&PID_817F',
}


def usb_serial(port, device_id):
    """Find the USB parent of the selected CDC port after Arduino closed it."""
    import winreg

    # Windows retains the CDC interface and its parent under the same ContainerID
    # while the board re-enumerates. No second port open or pyserial is needed.
    device = rf'SYSTEM\CurrentControlSet\Enum\USB\{device_id}'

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
        raise ValueError(f'Cannot identify a unique {device_id} device on {port}')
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


def wait_for_board(port, board_id):
    serial = usb_serial(port, USB_DEVICES[board_id])

    def selected_drives():
        return (drive for drive in removable_drives() if drive_serial(drive) == serial)

    return wait_for_volume(board_id, selected_drives)


if __name__ == '__main__':
    sys.exit(main())
