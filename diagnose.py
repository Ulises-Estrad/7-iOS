# /// script
# requires-python = ">=3.12,<3.13"
# dependencies = ["pymobiledevice3==11.84.0"]
# ///
"""Run uv run diagnose.py to read Ridge Racer 7's startup log over USB."""
import argparse
import asyncio
import sys
import time
from pathlib import Path

from pymobiledevice3.exceptions import PyMobileDevice3Exception
from pymobiledevice3.lockdown import create_using_usbmux
from pymobiledevice3.services.house_arrest import HouseArrestService
from pymobiledevice3.services.installation_proxy import InstallationProxyService
from pymobiledevice3.services.syslog import SyslogService
from pymobiledevice3.usbmux import list_devices


async def find_app(device, bundle):
    async with InstallationProxyService(device) as apps:
        query = {"ApplicationType": "User", "ReturnAttributes": [
            "CFBundleIdentifier", "CFBundleExecutable", "CFBundleVersion", "CFBundleDisplayName"]}
        if bundle:
            query["BundleIDs"] = [bundle]
        installed = await apps.lookup(query) or {}
    # Signing tools often change the bundle ID, but the Mach-O name stays the same.
    matches = [(bid, app) for bid, app in installed.items()
               if app.get("CFBundleExecutable") == "Seven" and (not bundle or bid == bundle)]
    if not matches:
        raise SystemExit("No installed Seven executable found. Install the signed Ridge Racer 7 IPA.")
    if len(matches) != 1:
        raise SystemExit("Multiple builds found. Choose --bundle from " + ", ".join(b for b, _ in matches))
    return matches[0]


async def live(device):
    async with SyslogService(device) as relay:
        async for line in relay.watch():
            if isinstance(line, bytes):
                line = line.decode(errors="replace")
            if "[RR7]" in line:
                print(line[line.index("[RR7]"):], flush=True)


async def fetch(device, bundle, previous):
    name = "Previous.log" if previous else "Startup.log"
    async with await HouseArrestService.create(device, bundle, documents_only=True) as files:
        names = await files.listdir("/Documents")
        if name not in names:
            raise SystemExit(f"USB Documents access verified. {name} hasn't been created yet.")
        path = "/Documents/" + name
        stat = await files.stat(path)
        if stat["st_ifmt"] != "S_IFREG" or int(stat["st_size"]) > 512 * 1024:
            raise SystemExit("Unexpected log size or file type.")
        return await files.get_file_contents(path)


async def main(args):
    deadline = time.monotonic() + args.wait
    while True:
        devices = [d for d in await list_devices() if d.connection_type == "USB"]
        if devices:
            break
        if time.monotonic() >= deadline:
            raise SystemExit("No USB iPhone. Connect it, unlock it and trust this computer.")
        await asyncio.sleep(2)
    if len(devices) != 1:
        raise SystemExit("Connect only the test phone.")
    async with await create_using_usbmux(autopair=False, connection_type="USB") as device:
        if not device.paired:
            raise SystemExit("Unlock the phone and trust this PC in Apple Devices.")
        bundle, app = await find_app(device, args.bundle)
        print(f"Ridge Racer 7 build {app.get('CFBundleVersion')} on iOS {device.product_version}", flush=True)
        if args.live:
            try:
                await asyncio.wait_for(live(device), timeout=args.live)
            except TimeoutError:
                pass
            return
        log = await fetch(device, bundle, args.previous)
        if args.out:
            with args.out.open("xb") as f:
                f.write(log)
        else:
            sys.stdout.buffer.write(log)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bundle", help="Resigned bundle ID if multiple copies are installed")
    parser.add_argument("--wait", type=int, default=0, help="Seconds to wait for USB")
    parser.add_argument("--out", type=Path, help="New local file for the selected log")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--previous", action="store_true", help="Read the previous launch")
    mode.add_argument("--live", type=int, metavar="SECONDS", help="Stream only [RR7] milestones")
    args = parser.parse_args()
    if args.live and args.out:
        parser.error("--out requires a saved log")
    try:
        asyncio.run(asyncio.wait_for(main(args), timeout=30 + args.wait + (args.live or 0)))
    except (PyMobileDevice3Exception, OSError, TimeoutError) as exc:
        raise SystemExit(f"USB read failed ({type(exc).__name__}). Check the phone is unlocked and trusted.")
