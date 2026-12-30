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

    async def refresh_write_size(self) -> None:
        """BlueZ can report the characteristic MTU as 20 just after connect.

        Wait briefly for the negotiated value to appear, and fall back to
        Bleak's AcquireWrite MTU probe if the property stays stale. Using a
        stale 20-byte chunk size makes file uploads fragment into hundreds of
        writes and time out on the panel.
        """
        char = self._client.services.get_characteristic(self.model.write_uuid)
        for _ in range(20):
            size = getattr(char, "max_write_without_response_size", None)
            if size and size > 20:
                self._max_write = size
                return
            await asyncio.sleep(0.1)
        backend = getattr(self._client, "_backend", None)
        acquire = getattr(backend, "_acquire_mtu", None)
        if acquire is not None:
            try:
                await acquire()
            except Exception as exc:  # noqa: BLE001
                log.debug("AcquireWrite MTU probe failed: %r", exc)
        mtu = getattr(backend, "mtu_size", 23) or 23
        if mtu > 23:
            self._max_write = min(512, mtu - 3)
            log.info("acquired BLE MTU %d (write chunk %d)", mtu, self._max_write)
        else:
            size = getattr(char, "max_write_without_response_size", None)
            if size and size > 20:
                self._max_write = size


def fit_panel_text(text: str, limit: int) -> str:
    """Trim to the panel's glyph limit, preferring a clause boundary + ellipsis."""
    if len(text) <= limit:
        return text
    if limit <= 3:
        return text[:limit]
    cut = text[:limit - 3]
    for punct in (".", "!", "?", ",", ";", ":"):
        pos = cut.rfind(punct)
        if pos >= max(8, limit // 2):
            return (cut[:pos + 1].rstrip() + "...")[:limit]
    space = cut.rfind(" ")
    if space >= max(1, limit // 2):
        cut = cut[:space]
    return cut.rstrip()[:limit - 3].rstrip() + "..."


COLOR_PRESETS = {
    "red": "ff0000",
    "green": "00ff44",
    "blue": "2f7cff",
    "cyan": "00e5ff",
    "yellow": "ffe000",
    "orange": "ff8a00",
    "purple": "b14cff",
    "white": "ffffff",
}
MIXED_PALETTE = [
    (255, 0, 0),
    (255, 138, 0),
    (255, 224, 0),
    (0, 255, 68),
    (0, 229, 255),
    (47, 124, 255),
    (177, 76, 255),
]


def parse_color(value: str) -> tuple[int, int, int]:
    raw = (value or "").strip().lower()
    if raw in COLOR_PRESETS:
        raw = COLOR_PRESETS[raw]
    text = raw.lstrip("#")
    if len(text) != 6:
        return (255, 0, 0)
    try:
        return (int(text[0:2], 16), int(text[2:4], 16), int(text[4:6], 16))
    except ValueError:
        return (255, 0, 0)


def mixed_color_runs(text: str) -> list[tuple[int, int, tuple[int, int, int]]]:
    """Assign a rotating palette color to each word, covering every character."""
    runs: list[tuple[int, int, tuple[int, int, int]]] = []
    word_index = 0
    i = 0
    n = len(text)
    while i < n:
        if text[i].isspace():
            j = i + 1
            while j < n and text[j].isspace():
                j += 1
            color = MIXED_PALETTE[word_index % len(MIXED_PALETTE)]
            runs.append((i, j - 1, color))
            i = j
            continue
        j = i
        while j < n and not text[j].isspace():
            j += 1
        color = MIXED_PALETTE[word_index % len(MIXED_PALETTE)]
        runs.append((i, j - 1, color))
        word_index += 1
        i = j
    if not runs:
        runs.append((0, 0, MIXED_PALETTE[0]))
    return runs


def pad_glyphs_to_height(glyphs: list[P.Glyph], target_height: int) -> list[P.Glyph]:
    """Center smaller rasterised glyphs inside the panel's native glyph height."""
    if target_height <= 0:
        return glyphs
    padded: list[P.Glyph] = []
    for glyph in glyphs:
        rows = [list(row) for row in glyph.rows]
        height = len(rows)
        if height < target_height:
            top = (target_height - height) // 2
            bottom = target_height - height - top
            blank = [0] * glyph.width
            rows = [[*blank] for _ in range(top)] + rows + [[*blank] for _ in range(bottom)]
        padded.append(P.Glyph(rows))
    return padded


def render_glyphs_fitted(text: str, font_size: int, panel_height: int) -> list[P.Glyph]:
    """Rasterise glyphs at ``font_size`` using the full ascender+descender box.

    The upstream renderer draws into an image exactly ``font_size`` tall, which
    clips descenders (p/g/y/q/j) and makes lowercase words unreadable. Reserve
    the full vertical extent and centre it inside the panel height instead.
    """
    from PIL import Image, ImageDraw, ImageFont

    def load_font(size: int):
        try:
            return ImageFont.load_default(size=size)
        except TypeError:  # Pillow < 10.1
            return ImageFont.load_default()

    reference = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
    size = max(6, min(int(font_size), panel_height))
    while size > 5:
        font = load_font(size)
        boxes = [font.getbbox(ch) for ch in reference]
        top = min(b[1] for b in boxes)
        bottom = max(b[3] for b in boxes)
        if bottom - top <= panel_height:
            break
        size -= 1
    boxes = [font.getbbox(ch) for ch in reference]
    top = min(b[1] for b in boxes)
    bottom = max(b[3] for b in boxes)
    extent = bottom - top
    draw_y = (panel_height - extent) // 2 - top

    glyphs: list[P.Glyph] = []
    for ch in text:
        if ch == " ":
            w = max(3, size // 3)
            glyphs.append(P.Glyph([[0] * w for _ in range(panel_height)]))
            continue
        left, _, right, _ = font.getbbox(ch)
        w = max(1, right - min(left, 0))
        img = Image.new("L", (w, panel_height), 0)
        ImageDraw.Draw(img).text((-min(left, 0), draw_y), ch, fill=255, font=font)
        px = img.load()
        rows = [[1 if px[x, y] >= 128 else 0 for x in range(w)]
                for y in range(panel_height)]
        glyphs.append(P.Glyph(rows))
    return glyphs


def rotate_glyphs_180(glyphs: list[P.Glyph]) -> list[P.Glyph]:
    """Rotate the whole text strip 180 degrees (for an upside-down mounted panel)."""
    rotated: list[P.Glyph] = []
    for glyph in reversed(glyphs):
        rows = [list(reversed(row)) for row in reversed(glyph.rows)]
        rotated.append(P.Glyph(rows))
    return rotated


def mirror_color_runs(runs: list[tuple[int, int, tuple[int, int, int]]],
                      n_chars: int) -> list[tuple[int, int, tuple[int, int, int]]]:
    """Remap character-indexed color runs after reversing the glyph order."""
    return [(n_chars - 1 - end, n_chars - 1 - start, color)
            for start, end, color in reversed(runs)]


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


def model_by_pid(model_pid: str | None) -> P.Model | None:
    if not model_pid:
        return None
    base = model_pid.strip().split("_", 1)[0].upper()
    if not base:
        return None
    for model in P.load_models():
        if model.pid.upper() == base:
            return model
    return None


async def send_text(text: str, address: str | None, name: str | None,
                    color: str, speed: int, timeout: float,
                    font_height: int = 16, flip: bool = False,
                    model_pid: str | None = None) -> None:
    dev: object
    model: P.Model | None = None
    direct_model = model_by_pid(model_pid) if address else None
    if direct_model is not None:
        model = direct_model
        dev = address
        adv_name = f"{model.pid} (direct)"
        log.info("panel %s (%s) model=%s (direct connect, no scan)",
                 adv_name, address, model.name)
    else:
        dev, model, adv_name = await find_panel(timeout, address, name)
        dev_address = getattr(dev, "address", str(dev))
        log.info("panel %s (%s) model=%s", adv_name, dev_address, model.name)
    last_error: Exception | None = None
    for attempt in range(2):
        try:
            async with PatchedPixelJoy(dev, model, auto_time_sync=False) as pj:
                await pj.refresh_write_size()
                props = pj.properties
                # Vendor app caps text at 600 with support600Txt, otherwise 100.
                # Exceeding the panel's glyph buffer on older firmware (P0AD
                # 1.6.5) causes garbled glyphs or a watchdog reboot.
                max_chars = 600 if (props and props.support_600_txt) else 100
                # PixelJoy's scroll loop repeats the final glyph across the loop
                # gap; end with a blank spacer glyph so the seam is blank instead
                # of repeating the last character (e.g. "oooo..." / "TTTT...").
                trailing_spaces = 1
                content_limit = max(1, max_chars - trailing_spaces)
                content = fit_panel_text(text, content_limit)
                if len(content) < len(text):
                    log.info("trimmed text from %d to %d chars for panel limit",
                             len(text), len(content))
                effective_text = content + (" " * trailing_spaces)
                requested_height = max(6, min(int(font_height), model.height))
                glyphs = render_glyphs_fitted(effective_text, requested_height, model.height)
                if not glyphs:
                    raise RuntimeError("empty text")
                mixed = (color or "").strip().lower() == "mixed"
                color_runs = mixed_color_runs(effective_text) if mixed else []
                if flip:
                    glyphs = rotate_glyphs_180(glyphs)
                    if color_runs:
                        color_runs = mirror_color_runs(color_runs, len(glyphs))
                # Tag 05 is the firmware text animation/display mode: 1 = scroll
                # left, 2 = scroll right. Mode 0 was paging through chunks.
                font_mode = 2 if flip else 1
                if mixed:
                    style = P.TextStyle(color_runs=color_runs,
                                        font_mode=font_mode,
                                        speed=max(0, min(255, speed)))
                else:
                    style = P.TextStyle(color=parse_color(color),
                                        font_mode=font_mode,
                                        speed=max(0, min(255, speed)))
                log.info("sending %d chars, height=%d, speed=%d, flip=%s, mode=%d, color=%s",
                         len(effective_text), requested_height, speed,
                         "yes" if flip else "no", font_mode, color)
                await pj.show_text(glyphs, style)
                await asyncio.sleep(0.8)
                log.info("text sent (%d chars, %d glyphs, write=%s)",
                         len(effective_text), len(glyphs), pj._max_write)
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
    parser.add_argument("--model", default="",
                        help="PixelJoy model PID (e.g. P0AD) for direct connect without scanning")
    parser.add_argument("--color", default="red",
                        help="Color id (red/green/blue/cyan/yellow/orange/purple/white), hex RRGGBB, or mixed")
    parser.add_argument("--font-height", type=int, default=16,
                        help="Rasterised glyph height in pixels (padded/centered to panel height)")
    parser.add_argument("--speed", type=int, default=25,
                        help="Scroll speed step (12 slow, 25 normal, 50 fast)")
    parser.add_argument("--flip", action="store_true",
                        help="Rotate text 180 degrees and scroll right for an upside-down panel")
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
                              args.color,
                              args.speed,
                              args.timeout,
                              args.font_height,
                              args.flip,
                              args.model))
    except Exception as exc:  # noqa: BLE001
        print(f"error: {type(exc).__name__}: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
