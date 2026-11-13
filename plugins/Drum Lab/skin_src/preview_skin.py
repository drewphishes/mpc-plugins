#!/usr/bin/env python3
"""Approximate desktop preview of skins/TUI.json: one PNG per tab in build/skin-preview/.

This is a layout check only (bounds, overlaps, the right-edge Q-Link sidebar zone). The MPC
draws its own fonts and live values; the real look must be confirmed on the hardware.

    python3 "plugins/Drum Lab/skin_src/preview_skin.py"
"""

import json
import math
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
SKINS = os.path.join(PROJECT, "skins")
OUT = os.path.join(PROJECT, "build", "skin-preview")
HEADER = 110            # the MPC's own header above the tab area
W, H = 1280, 800


def argb(s):
    v = int(s, 16) if s not in ("0", "") else 0
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255, (v >> 24) & 255)


def font(size, bold=False):
    for path in ("/System/Library/Fonts/Supplemental/Arial Bold.ttf" if bold else "/System/Library/Fonts/Supplemental/Arial.ttf",
                 "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
        if os.path.exists(path):
            return ImageFont.truetype(path, int(size))
    return ImageFont.load_default()


def rect(b):
    x, y, w, h = [float(v) for v in b.replace(",", " ").split()]
    return x, y, w, h


def load_params():
    with open(os.path.join(PROJECT, "build", "params.json")) as f:
        d = json.load(f)
    ps = d["params"] if isinstance(d, dict) else d
    return {"Parameter %d" % p["index"]: p for p in ps}


PARAMS = load_params()


def param_of(handle):
    return PARAMS.get(handle.split("/")[-1])


def paste(canvas, name, x, y, w=None, h=None, frames=1, frame=0):
    path = os.path.join(SKINS, name)
    if not os.path.exists(path):
        return
    img = Image.open(path).convert("RGBA")
    fh = img.height // frames
    img = img.crop((0, frame * fh, img.width, (frame + 1) * fh))
    if w and h and (img.width > w or img.height > h):
        img = img.resize((int(w), int(h)))
    canvas.alpha_composite(img, (int(x + ((w or img.width) - img.width) / 2), int(y + ((h or img.height) - img.height) / 2)))


def draw_label(d, data, handle, x, y, w, h):
    ts = data["textStyle"]
    size = ts["font"]["height"] * 0.8
    f = font(size, "Bold" in ts["font"]["style"] or "SemiBold" in ts["font"]["style"])
    p = param_of(handle) if handle.startswith("Parameter") else None
    if data["type"] == "Text":
        t = data.get("text", "")
    elif p is None:
        t = "?"
    else:
        t = p["name"] if data["type"] == "Name" else p["display"]
    if ts.get("case") == "Upper Case":
        t = t.upper()
    tw = d.textlength(t, font=f)
    j = ts["justification"]
    tx = x + (w - tw) / 2 if "horizontallyCentred" in j else (x + w - tw if "right" in j else x)
    ty = y + (h - size) / 2 if "verticallyCentred" in j else y
    d.text((tx, ty), t, fill=argb(ts["colour"]), font=f)


def draw_entries(canvas, entries, defs, ox, oy, remap):
    d = ImageDraw.Draw(canvas)
    for e in entries:
        cd = e["componentData"]
        b = e["bounds"]
        if b.get("whenVisible") == "WhenFocussed":
            continue
        x, y, w, h = rect(b["bounds"])
        x, y = x + ox, y + oy
        local = dict(remap)
        for m in e["handle remapping"]["map"]:
            local[m["key"]] = remap.get(m["value"], m["value"])
        data = cd["data"]
        handle = local.get(data.get("handleName", ""), data.get("handleName", ""))
        t = cd["type"]
        if t in defs:
            comp = defs[t]
            bg = comp["backgroundData"]["unfocussed"]["colour"]
            if argb(bg)[3]:
                d.rectangle([x, y, x + w - 1, y + h - 1], fill=argb(bg))
            draw_entries(canvas, comp["componentsData"], defs, x, y, local)
        elif t == "Image":
            if data.get("image"):
                paste(canvas, data["image"], x, y, w, h)
            elif argb(data["colour"])[3]:
                d.rectangle([x, y, x + w - 1, y + h - 1], fill=argb(data["colour"]))
        elif t == "Label":
            draw_label(d, data, handle, x, y, w, h)
        elif t == "Knob":
            p = param_of(handle)
            frame = int(round((p["default"] if p else 0) * (data.get("numFrames", 1) - 1)))
            paste(canvas, data.get("filmStrip", ""), x, y, None, None, data.get("numFrames", 1), frame)
        elif t == "Button":
            paste(canvas, data["offImage"], x, y, w, h)
        elif t == "Indicator":
            paste(canvas, data["offImage"], x, y, w, h)
        elif t == "Meter":
            paste(canvas, data["inactiveImage"], x, y, w, h)
            lit = Image.open(os.path.join(SKINS, data["peakImage"])).convert("RGBA").resize((int(w), int(h)))
            cut = int(h * 0.4)
            canvas.alpha_composite(lit.crop((0, cut, int(w), int(h))), (int(x), int(y + cut)))
        elif t == "Plotter":
            d.rectangle([x, y, x + w - 1, y + h - 1], fill=argb(data["backgroundColour"]))
            pts = [(x + i, y + h / 2 - math.sin(i / w * 6.28) * h * 0.4) for i in range(int(w))]
            d.line(pts, fill=argb(data["lineColourStart"]), width=2)
        elif t == "Slider":
            if data.get("thumbImage"):
                paste(canvas, data["thumbImage"], x, y, w, h)
        elif t == "XYPad":
            paste(canvas, data["image"], x, y, w, h)


def main():
    with open(os.path.join(SKINS, "TUI.json")) as f:
        tui = json.load(f)["pageData"]
    defs = {c["key"]: c["value"] for c in tui["componentDefinitions"]["localComponentDefinitions"]}
    os.makedirs(OUT, exist_ok=True)
    for tab in tui["tabs"]:
        canvas = Image.new("RGBA", (W, H), (0, 0, 0, 255))
        d = ImageDraw.Draw(canvas)
        d.rectangle([0, 0, W, HEADER - 1], fill=(40, 40, 44, 255))
        d.text((20, 40), "(MPC header)", fill=(120, 120, 120, 255), font=font(24))
        root = tab["componentDefinition"]
        d.rectangle([0, HEADER, W, H], fill=argb(root["backgroundData"]["unfocussed"]["colour"]))
        draw_entries(canvas, root["componentsData"], defs, 0, HEADER, {})
        for qb in tab["qlinkBoundsData"]:
            x, y, w, h = rect(qb)
            d.rectangle([x, y + HEADER, x + w, y + h + HEADER], outline=(232, 163, 61, 160), width=2)
        d.line([1025, HEADER, 1025, H], fill=(255, 60, 60, 255), width=1)   # Q-Link sidebar can cover x >= ~1025
        path = os.path.join(OUT, "%s.png" % tab["tabName"])
        canvas.convert("RGB").save(path)
        print("preview: %s" % path)


if __name__ == "__main__":
    main()
