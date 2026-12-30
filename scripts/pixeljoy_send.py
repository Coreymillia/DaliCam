#!/usr/bin/env python3
"""Send AutoBot reply text to a PixelJoy BLE LED matrix panel.

Uses the vendored pixeljoy protocol/client modules and forces the negotiated
BLE MTU to 512 instead of Bleak's Linux/BlueZ default of 23, which otherwise
breaks multi-byte A2 uploads into tiny chunks.
"""

from __future__ import annotations

import argparse
import asyncio
import logging
import sys
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:
    sys.path.insert(0, str(_HERE))

from bleak import BleakScanner  # noqa: E402
from pixeljoy.client import PixelJoy  # noqa: E402
from pixeljoy import protocol as P  # noqa: E402
from pixeljoy.render import render_glyphs  # noqa: E402

log = logging.getLogger("pixeljoy-send")


class PatchedPixelJoy(PixelJoy):
    @property
    def mtu(self) -> int:
        return 512


def parse_color(value: str) -> tuple[int, int, int]:
    text = (value or "").strip().lstrip("#")
    if len(text) != 6:
        return (255, 0, 0)
    try:
        return (int(text[0:2], 16), int(text[2:4], 16), int(text[4:6], 16))
    except ValueError:
        return (255, 0, 0)


def infer_model(name: str | None, models: list[P.Model]) -> P.Model | None:
    if not name:
        return None
    base = name.split("_", 1)[0].upper()
    for model in models:
        if model.pid.upper() == base:
            return model
    return None


async def find_panel(timeout: float, address: str | None, name: str | None):
    models = P.load_models()
    hits: list[tuple[object, P.Model, str]] = []

    def match(dev, adv):
        adv_name = adv.local_name or dev.name or ""
        if address and dev.address.lower() != address.lower():
            return False
        if name and name.lower() not in adv_name.lower():
            return False
        model = P.match_model(adv_name, adv.service_uuids, models)
        if model is None:
            model = infer_model(adv_name, models)
        if model is None:
            return False
        hits.append((dev, model, adv_name))
        return True

    device = await BleakScanner.find_device_by_filter(match, timeout=timeout)
    if device is None or not hits:
        raise RuntimeError("PixelJoy panel not found (phone app connected or out of range?)")
    await asyncio.sleep(0.5)
    return hits[-1]


async def scan_panels(timeout: float) -> int:
    models = P.load_models()
    seen = await BleakScanner.discover(timeout=timeout, return_adv=True)
    rows = []
    for dev, adv in seen.values():
        adv_name = adv.local_name or dev.name or ""
        model = P.match_model(adv_name, adv.service_uuids, models) or infer_model(adv_name, models)
        if model is None:
            continue
        rows.append((adv.rssi if adv.rssi is not None else -999,
                     dev.address,
                     adv_name,
                     f"{model.name} {model.width}x{model.height}"))
    rows.sort(reverse=True)
    if not rows:
        print("No PixelJoy panels found.")
        return 1
    for rssi, address, name, model in rows:
        print(f"{name}\t{address}\t{model}\trssi={rssi}")
    return 0


async def send_text(text: str, address: str | None, name: str | None,
                    color: tuple[int, int, int], speed: int, timeout: float) -> None:
    dev, model, adv_name = await find_panel(timeout, address, name)
    log.info("panel %s (%s) model=%s", adv_name, dev.address, model.name)
    last_error: Exception | None = None
    for attempt in range(2):
        try:
            async with PatchedPixelJoy(dev, model, auto_time_sync=False) as pj:
                glyphs = render_glyphs(text, model.height)
                if not glyphs:
                    raise RuntimeError("empty text")
                style = P.TextStyle(color=color, speed=max(0, min(255, speed)))
                await pj.show_text(glyphs, style)
                await asyncio.sleep(0.8)
                log.info("text sent (%d chars, %d glyphs)", len(text), len(glyphs))
                return
        except Exception as exc:  # noqa: BLE001
            last_error = exc
            log.warning("attempt %d failed: %r", attempt + 1, exc)
            if attempt == 0:
                await asyncio.sleep(1.0)
    if last_error is not None:
        raise last_error


def main() -> int:
    parser = argparse.ArgumentParser(description="Send text to a PixelJoy LED panel")
    parser.add_argument("text", nargs="?", default="")
    parser.add_argument("--text-file", default="")
    parser.add_argument("--address", default="")
    parser.add_argument("--name", default="")
    parser.add_argument("--color", default="ff0000")
    parser.add_argument("--speed", type=int, default=50)
    parser.add_argument("--timeout", type=float, default=12.0)
    parser.add_argument("--scan", action="store_true")
    args = parser.parse_args()

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")

    if args.scan:
        try:
            return asyncio.run(scan_panels(args.timeout))
        except Exception as exc:  # noqa: BLE001
            print(f"error: {type(exc).__name__}: {exc}", file=sys.stderr)
            return 1

    if args.text_file:
        try:
            text = Path(args.text_file).read_text(encoding="utf-8", errors="replace")
        except OSError as exc:
            print(f"error: could not read text file: {exc}", file=sys.stderr)
            return 1
    else:
        text = args.text
    text = " ".join(text.split())
    if not text:
        print("error: no text to send", file=sys.stderr)
        return 1
    if len(text) > 600:
        text = text[:600]

    try:
        asyncio.run(send_text(text,
                              args.address.strip() or None,
                              args.name.strip() or None,
                              parse_color(args.color),
                              args.speed,
                              args.timeout))
    except Exception as exc:  # noqa: BLE001
        print(f"error: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
