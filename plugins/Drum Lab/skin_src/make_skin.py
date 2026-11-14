#!/usr/bin/env python3
"""Generate the hand-written MPC skin for Drum Lab (Milestone 1 probe build).

Writes plugins/Drum Lab/skins/: TUI.json, Q-Links.json and every PNG the skin uses.
build.py copies skins/ verbatim into "Plugin Skins/" (gen_ui.py is skipped when skins/ exists).

Run after a native build (it reads build/params.json to find parameter indices by name):

    python3 tools/build.py "plugins/Drum Lab" --target native
    python3 "plugins/Drum Lab/skin_src/make_skin.py"
    python3 tools/build.py "plugins/Drum Lab"

Visual direction: "Modern Analog Hybrid" - flat charcoal / slate, cream text, amber status.
"""

import json
import os
import subprocess
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
SDK = os.path.dirname(os.path.dirname(PROJECT))
OUT = os.path.join(PROJECT, "skins")
sys.path.insert(0, os.path.join(SDK, "tools"))

import gen_ui  # noqa: E402  (reuse the SDK's ordered-JSON writer and component builders)
from gen_ui import Obj, obj, dump_json, action, entry, component_definition, overlay_component  # noqa: E402

# ---------------------------------------------------------------------------------------------
# Palette (ARGB for the skin, RGBA for PIL)
# ---------------------------------------------------------------------------------------------
BG = "ff1b1c1f"        # charcoal
PANEL = "ff25272c"     # slate panel
PANEL_EDGE = "ff34373e"
CREAM = "fff1e9d8"
MUTED = "ff8b9099"
AMBER = "ffe8a33d"
AMBER_DIM = "ff5a4224"

STYLE = {"background": BG, "accent": AMBER, "text": CREAM, "muted": MUTED}


def rgba(argb):
    v = int(argb, 16)
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255, (v >> 24) & 255)


# ---------------------------------------------------------------------------------------------
# Parameters by name (from build/params.json)
# ---------------------------------------------------------------------------------------------
def load_params():
    path = os.path.join(PROJECT, "build", "params.json")
    if not os.path.exists(path):
        sys.exit("make_skin: %s missing. Run: python3 tools/build.py \"plugins/Drum Lab\" --target native" % path)
    with open(path) as f:
        data = json.load(f)
    params = data["params"] if isinstance(data, dict) else data
    return {p["name"]: p for p in params}


PARAMS = load_params()


def P(name):
    if name not in PARAMS:
        sys.exit("make_skin: no parameter named %r" % name)
    return "Parameter %d" % PARAMS[name]["index"]


def idx(name):
    return PARAMS[name]["index"]


# ---------------------------------------------------------------------------------------------
# Artwork
# ---------------------------------------------------------------------------------------------
def save(img, name):
    img.save(os.path.join(OUT, name))
    return name


def make_art():
    # Meter: 26 x 300 vertical bar. Unlit, lit (amber gradient into cream at the top).
    w, h = 26, 300
    off = Image.new("RGBA", (w, h), rgba(PANEL))
    d = ImageDraw.Draw(off)
    for y in range(4, h, 6):                      # segment ticks
        d.rectangle([3, y, w - 4, y + 3], fill=rgba(PANEL_EDGE))
    save(off, "meter_off.png")
    lit = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(lit)
    a, c = rgba(AMBER), rgba(CREAM)
    for y in range(4, h, 6):
        t = 1.0 - y / h                           # 0 at bottom, 1 at top
        col = tuple(int(a[i] + (c[i] - a[i]) * max(0.0, t - 0.75) * 4) for i in range(3)) + (255,)
        d.rectangle([3, y, w - 4, y + 3], fill=col)
    save(lit, "meter_on.png")
    rms = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(rms)
    for y in range(4, h, 6):
        d.rectangle([3, y, w - 4, y + 3], fill=rgba(AMBER_DIM))
    save(rms, "meter_rms.png")

    # Film strips for plugin-driven displays. The MPC redraws a film-strip Knob when the plugin
    # reports a change (audioMasterAutomate); frames are stacked top to bottom, frame 0 = value 0.
    # Keep each strip under 12288 px tall.
    def meter_strip(fname, mw, mh, frames):
        strip = Image.new("RGBA", (mw, mh * frames), (0, 0, 0, 0))
        segs = list(range(4, mh, 6))
        for k in range(frames):
            lit_from = mh - int(round(mh * k / (frames - 1)))     # pixels at or below this are lit
            d = ImageDraw.Draw(strip)
            oy = k * mh
            d.rectangle([0, oy, mw - 1, oy + mh - 1], fill=rgba(PANEL))
            for y in segs:
                t = 1.0 - y / mh
                if y >= lit_from:
                    col = tuple(int(a[i] + (c[i] - a[i]) * max(0.0, t - 0.75) * 4) for i in range(3)) + (255,)
                else:
                    col = rgba(PANEL_EDGE)
                d.rectangle([3, oy + y, mw - 4, oy + y + 3], fill=col)
        save(strip, fname)
    meter_strip("meter_strip.png", 26, 290, 41)
    meter_strip("meter_strip_s.png", 26, 160, 41)

    dots = Image.new("RGBA", (30, 150 * 31), (0, 0, 0, 0))
    d = ImageDraw.Draw(dots)
    for k in range(31):
        y = k * 150 + int(round((1 - k / 30.0) * (150 - 18)))
        d.ellipse([6, y + 2, 23, y + 17], fill=rgba(CREAM))
    save(dots, "dot_strip.png")

    lamp = Image.new("RGBA", (24, 48), (0, 0, 0, 0))
    d = ImageDraw.Draw(lamp)
    d.ellipse([3, 3, 20, 20], fill=rgba(PANEL_EDGE))
    d.ellipse([3, 27, 20, 44], fill=rgba(AMBER))
    save(lamp, "lamp_strip.png")

    # Curve dot (slider thumb) and XY puck.
    dot = Image.new("RGBA", (18, 18), (0, 0, 0, 0))
    ImageDraw.Draw(dot).ellipse([2, 2, 15, 15], fill=rgba(CREAM))
    save(dot, "dot.png")
    puck = Image.new("RGBA", (44, 44), (0, 0, 0, 0))
    d = ImageDraw.Draw(puck)
    d.ellipse([2, 2, 41, 41], outline=rgba(AMBER), width=4)
    d.ellipse([16, 16, 27, 27], fill=rgba(AMBER))
    save(puck, "puck.png")

    # Status lamp.
    for name, col in (("lamp_on.png", AMBER), ("lamp_off.png", PANEL_EDGE)):
        img = Image.new("RGBA", (24, 24), (0, 0, 0, 0))
        ImageDraw.Draw(img).ellipse([3, 3, 20, 20], fill=rgba(col))
        save(img, name)

    # Swap button (44 x 56): two arrows.
    for name, fg, bg in (("swap_on.png", BG, AMBER), ("swap_off.png", CREAM, PANEL_EDGE)):
        img = Image.new("RGBA", (44, 56), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        d.rounded_rectangle([0, 0, 43, 55], radius=8, fill=rgba(bg))
        f = rgba(fg)
        d.line([10, 21, 34, 21], fill=f, width=3); d.polygon([(34, 15), (40, 21), (34, 27)], fill=f)
        d.line([10, 35, 34, 35], fill=f, width=3); d.polygon([(10, 29), (4, 35), (10, 41)], fill=f)
        save(img, name)

    # XY pad backdrop: 300 x 300 with a log-frequency grid (100 Hz, 1 kHz, 10 kHz) and 0 dB line.
    import math
    img = Image.new("RGBA", (300, 300), rgba(PANEL))
    d = ImageDraw.Draw(img)
    lo, hi = math.log(20.0), math.log(20000.0)
    for f in (100, 1000, 10000):
        x = int((math.log(f) - lo) / (hi - lo) * 299)
        d.line([x, 0, x, 299], fill=rgba(PANEL_EDGE), width=1)
    for db in (-12, -6, 6, 12):
        y = int((1 - (db + 18) / 36.0) * 299)
        d.line([0, y, 299, y], fill=rgba(PANEL_EDGE), width=1)
    d.line([0, 150, 299, 150], fill=rgba(MUTED), width=1)
    d.rectangle([0, 0, 299, 299], outline=rgba(PANEL_EDGE), width=2)
    save(img, "xy_grid.png")

    # Film-strip knobs and toggles from the SDK UI kit, amber theme.
    subprocess.check_call([sys.executable, os.path.join(SDK, "tools", "make_ui_kit.py"), "--out", OUT,
                           "--theme", "amber", "--only", "knob_uni,knob_bi,toggle_on,toggle_off", "--quiet"])
    kit_json = os.path.join(OUT, "kit.json")   # the kit's own index; the MPC does not need it
    if os.path.exists(kit_json):
        os.remove(kit_json)


# ---------------------------------------------------------------------------------------------
# Small builders
# ---------------------------------------------------------------------------------------------
def text_style(colour, height, style="Regular", justification="left verticallyCentred", case="Original"):
    return obj(("version", 1),
               ("font", obj(("version", 1), ("name", "Titillium Web"), ("style", style), ("height", float(height)))),
               ("colour", colour), ("justification", justification), ("case", case))


def text(name, s, bounds, colour=CREAM, height=26, style="Regular", just="left verticallyCentred", case="Original"):
    data = obj(("version", 1), ("textStyle", text_style(colour, height, style, just, case)),
               ("type", "Text"), ("handleName", "Invalid"), ("text", s))
    return entry(name, "Label", data, bounds, "No", "Show", "Always")


def value_label(name, handle, bounds, colour=CREAM, height=26, style="Regular", just="left verticallyCentred"):
    data = obj(("version", 1), ("textStyle", text_style(colour, height, style, just)),
               ("type", "Value"), ("handleName", handle))
    return entry(name, "Label", data, bounds, "No", "Show", "Always")


def panel(name, bounds, colour=PANEL):
    data = obj(("version", 2), ("imageType", "Regular"), ("colour", colour), ("image", ""))
    return entry(name, "Image", data, bounds, "No", "Show", "Always")


def image(name, file, bounds):
    data = obj(("version", 2), ("imageType", "Regular"), ("colour", "0"), ("image", file))
    return entry(name, "Image", data, bounds, "No", "Show", "Always")


def slot(name, comp, handle, bounds):
    """A parameter-bound slot that uses one of the shared components below."""
    return entry(name, comp, obj(("version", 1), ("handleName", "Data")), bounds, "Yes", "Hide", "Always",
                 remap=[("Data", handle)])


def meter(name, handle, bounds):
    data = obj(("version", 3), ("direction", "Up"), ("invert", False),
               ("inactiveImage", "meter_off.png"), ("peakImage", "meter_on.png"), ("rmsImage", "meter_rms.png"),
               ("peakHandle", handle), ("rmsHandle", handle), ("peakHoldHandle", "Hold/" + handle),
               ("peakHoldSize", 4), ("peakHoldColour", CREAM))
    return entry(name, "Meter", data, bounds, "No", "Show", "Always")


def plotter(name, handle, bounds):
    data = obj(("version", 1), ("backgroundColour", PANEL), ("lineColourStart", AMBER), ("lineColourEnd", AMBER),
               ("horizLineGradient", False), ("lineWidth", 2.0), ("fillColourStart", "40e8a33d"),
               ("fillColourEnd", "00e8a33d"), ("horizFillGradient", False), ("fillZero", 0.0),
               ("dataHandle", handle))
    return entry(name, "Plotter", data, bounds, "No", "Show", "Always")


def curve_dot(name, handle, bounds):
    data = obj(("version", 4), ("sliderType", "TrackAndThumb"), ("direction", "Vertical"),
               ("thumbImage", "dot.png"), ("thumbTrackVisible", False), ("revealedImage", ""),
               ("revealType", "Normal"), ("handleName", handle))
    return entry(name, "Slider", data, bounds, "No", "Show", "Always")


def strip(name, handle, bounds, image, frames):
    """A display-only film strip (Knob widget, no actions) that follows a plugin-driven parameter."""
    data = obj(("version", 5), ("knobType", "FilmStrip"), ("filmStrip", image), ("numFrames", frames),
               ("invert", False), ("dragOrientation", "Vertical"), ("handleName", handle))
    return entry(name, "Knob", data, bounds, "No", "Show", "Always")


def indicator(name, handle, bounds):
    data = obj(("version", 1), ("onImage", "lamp_on.png"), ("offImage", "lamp_off.png"),
               ("indicatorId", 1), ("numIndicatorsInGroup", 2), ("handleName", handle))
    return entry(name, "Indicator", data, bounds, "No", "Show", "Always")


def swap_button(name, handle, bounds):
    # Same image in both states: the button flips On/Off on every tap (each flip is one swap).
    data = obj(("version", 2), ("onImage", "swap_off.png"), ("offImage", "swap_off.png"), ("buttonId", 1),
               ("numButtonsInGroup", 1), ("handleName", handle), ("gestureBehaviour", "Instant"))
    return entry(name, "Button", data, bounds, "No", "Show", "Always")


def xy_pad(name, xh, yh, bounds):
    data = obj(("version", 1), ("xPositionHandle", xh), ("yPositionHandle", yh), ("image", "puck.png"))
    return entry(name, "XYPad", data, bounds, "Yes", "Show", "Always")


def numeric_component():
    """Name / value slot whose double-tap or Enter opens the numeric keypad overlay."""
    children = [gen_ui.focus_child(STYLE),
                entry("name", "Label", gen_ui.label_data("Name", MUTED, 26.0), "15 12 250 36", "No", "Show", "Always"),
                entry("value", "Label", gen_ui.label_data("Value", CREAM, 34.0), "15 50 250 44", "No", "Show", "Always")]
    return component_definition(gen_ui.control_actions("numeric overlay"), children, PANEL)


def numeric_overlay_data():
    return obj(("version", 1), ("version", 1), ("actions", [gen_ui.focus_lost_action()]), ("handleName", "Data"))


# ---------------------------------------------------------------------------------------------
# Tabs
# ---------------------------------------------------------------------------------------------
COL0 = gen_ui.SLOT_X[0]
ROWS = gen_ui.SLOT_Y
SW, SH = gen_ui.SLOT_W, gen_ui.SLOT_H
COL0_QLINK = ["%d 30 %d 590" % (COL0 + 10, SW - 20)]   # highlight for the left column of four


def col0(i):
    return "%d %d %d %d" % (COL0, ROWS[i], SW, SH)


def main_tab():
    c = [panel("left panel", "12 36 300 580"),
         text("title", "dBerg  DRUM LAB", "24 0 420 36", CREAM, 30, "Bold"),
         text("subtitle", "M1d live display probe", "440 0 300 36", MUTED, 22),
         slot("Output", "knobUni", P("Output"), col0(0)),
         slot("Input", "knobBi", P("Input"), col0(1)),
         slot("Mix", "knobUni", P("Mix"), col0(2)),
         slot("Bypass", "toggle", P("Bypass"), col0(3))]

    # Meters
    c.append(panel("meter panel", "330 36 330 400"))
    c.append(text("meters", "LEVEL", "346 40 200 30", MUTED, 22, "SemiBold"))
    xs = [366, 402, 470, 506]
    for x, nm in zip(xs, ("In L", "In R", "Out L", "Out R")):
        c.append(strip(nm, P(nm), "%d 76 26 290" % x, "meter_strip.png", 41))
    c.append(text("in lbl", "IN", "360 380 70 30", MUTED, 22, just="horizontallyCentred verticallyCentred"))
    c.append(text("out lbl", "OUT", "464 380 70 30", MUTED, 22, just="horizontallyCentred verticallyCentred"))
    c.append(value_label("in val", P("In L"), "560 90 96 30", CREAM, 20))
    c.append(value_label("out val", P("Out L"), "560 140 96 30", CREAM, 20))
    c.append(text("in val cap", "in L", "560 66 96 24", MUTED, 18))
    c.append(text("out val cap", "out L", "560 116 96 24", MUTED, 18))

    # Modified lamp
    c.append(panel("status panel", "676 36 330 120"))
    c.append(strip("modified", P("Modified"), "694 64 24 24", "lamp_strip.png", 2))
    c.append(text("modified lbl", "MODIFIED", "728 58 240 36", CREAM, 24, "SemiBold"))
    c.append(text("modified hint", "lights when Output/Input/Mix/Bypass", "694 98 310 26", MUTED, 18))
    c.append(text("modified hint2", "differ from the selected preset", "694 120 310 26", MUTED, 18))

    # Order strip: 5 slots, 4 swap buttons between them.
    c.append(panel("chain panel", "330 452 676 164"))
    c.append(text("chain", "SIGNAL CHAIN   (tap a swap button: it beeps)", "346 456 600 34", MUTED, 22, "SemiBold"))
    # 5 slots of 92 px + 4 gaps of 50 px (a 44 px swap button each) = 660 px: x 340 .. 1000.
    x, y = 340, 506
    for s in range(5):
        c.append(panel("slot bg %d" % s, "%d %d 92 64" % (x, y), PANEL_EDGE))
        c.append(value_label("slot %d" % (s + 1), P("Slot %d" % (s + 1)), "%d %d 92 64" % (x, y), CREAM, 24,
                             "SemiBold", "horizontallyCentred verticallyCentred"))
        x += 92
        if s < 4:
            c.append(swap_button("swap %d" % (s + 1), P("Swap %d-%d" % (s + 1, s + 2)), "%d %d 44 56" % (x + 3, y + 4)))
            x += 50
    return component_definition([], c, BG)


def probe_tab():
    c = [panel("left panel", "12 36 300 580"),
         text("title", "PROBE  -  hardware checks", "24 0 600 36", CREAM, 30, "Bold"),
         slot("LFO Rate", "knobUni", P("LFO Rate"), col0(0)),
         slot("XY Freq", "knobUni", P("XY Freq"), col0(1)),
         slot("XY Gain", "knobBi", P("XY Gain"), col0(2)),
         slot("Notify", "knobUni", P("Notify"), col0(3))]

    # 1. Meter with peak hold, and a plotter, both driven by the probe LFO.
    c.append(panel("p1", "330 36 360 210"))
    c.append(text("p1 t", "1  METER + PLOT", "344 40 300 30", MUTED, 20, "SemiBold"))
    c.append(strip("lfo meter", P("Probe LFO"), "346 76 26 160", "meter_strip_s.png", 41))   # film strip
    c.append(meter("lfo meter b", P("LFO B"), "380 76 26 160"))                               # native Meter, for comparison
    c.append(text("m a", "A", "346 238 26 14", MUTED, 13, just="horizontallyCentred verticallyCentred"))
    c.append(text("m b", "B", "380 238 26 14", MUTED, 13, just="horizontallyCentred verticallyCentred"))
    c.append(plotter("lfo plot", P("Probe LFO"), "418 76 262 160"))

    # 2. Dotted curve: 8 thumbs driven by a travelling wave.
    c.append(panel("p2", "330 256 360 196"))
    c.append(text("p2 t", "2  CURVE DOTS", "344 260 300 30", MUTED, 20, "SemiBold"))
    for i in range(8):
        c.append(strip("curve %d" % (i + 1), P("Curve %d" % (i + 1)), "%d 294 30 150" % (352 + i * 41), "dot_strip.png", 31))

    # 3. XY pad (future EQ point dragging).
    c.append(panel("p3", "704 36 310 416"))
    c.append(text("p3 t", "3  XY PAD (drag)", "716 40 280 30", MUTED, 20, "SemiBold"))
    c.append(image("xy grid", "xy_grid.png", "709 76 300 300"))
    c.append(xy_pad("xy", P("XY Freq"), P("XY Gain"), "709 76 300 300"))
    c.append(value_label("xy f", P("XY Freq"), "716 384 140 30", CREAM, 22))
    c.append(value_label("xy g", P("XY Gain"), "866 384 140 30", CREAM, 22))
    c.append(text("xy hint", "values should follow your finger", "716 414 290 30", MUTED, 18))

    # 4. Notes.
    c.append(panel("p4", "330 466 684 150"))
    notes = ["4  NOTIFY (bottom left): Own thread (default) / Audio thread / Off.",
             "A = film strip, B = native Meter, wave = Plotter, dots = film strips.",
             "If the MPC stutters or freezes, set Notify back to Off."]
    for i, s in enumerate(notes):
        c.append(text("note %d" % i, s, "344 %d 660 34" % (474 + i * 40), CREAM if i == 0 else MUTED, 21))
    return component_definition([], c, BG)


def build_tui():
    defs = [("knobUni", gen_ui.knob_component(STYLE, "knob overlay", ("knob_uni.png", 127, 90), 127)),
            ("knobBi", gen_ui.knob_component(STYLE, "knob overlay bipolar", ("knob_bi.png", 127, 90), 127, bipolar=True)),
            ("toggle", gen_ui.toggle_component(STYLE, "knob overlay")),
            ("numericSlot", numeric_component()),
            ("knob overlay", overlay_component("KnobOverlay", gen_ui.knob_overlay_data(False), BG)),
            ("knob overlay bipolar", overlay_component("KnobOverlay", gen_ui.knob_overlay_data(True), BG)),
            ("numeric overlay", overlay_component("NumericOverlay", numeric_overlay_data(), BG))]

    def tab(name, i, comp):
        return obj(("version", 1), ("tabName", name), ("fnKeyIndex", i), ("fnKeySubIndex", 0),
                   ("componentDefinition", comp), ("qlinkBoundsData", list(COL0_QLINK)))

    replacements = [obj(("key", P("Bypass")), ("value", ["Off", "On"])),
                    obj(("key", P("Notify")), ("value", ["Off", "Audio thread", "Own thread"]))]
    page = obj(("version", 1),
               ("componentDefinitions", obj(("version", 2), ("importFiles", []),
                                            ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in defs]))),
               ("replacementStrings", replacements),
               ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("tabs", [tab("MAIN", 0, main_tab()), tab("PROBE", 1, probe_tab())]))
    return obj(("pageData", page))


def build_qlinks():
    def column0(names):
        # Left screen column (top to bottom) on the left knob column: Q-Links 13, 9, 5, 1.
        m = {q: -1 for q in range(1, 17)}
        for q, n in zip((13, 9, 5, 1), names):
            m[q] = idx(n)
        return Obj(("Q-Link %d" % q, m[q]) for q in range(1, 17))

    entries = [obj(("Tab", 1), ("SubTab", 1), ("Bank Direction", "Column"),
                   ("Q-Links", column0(["Output", "Input", "Mix", "Bypass"]))),
               obj(("Tab", 2), ("SubTab", 1), ("Bank Direction", "Column"),
                   ("Q-Links", column0(["LFO Rate", "XY Freq", "XY Gain", "Notify"])))]
    prog = ["Output", "Input", "Mix", "Bypass"]
    program = Obj(("Q-Link %d" % (q + 1), idx(prog[q]) if q < len(prog) else -1) for q in range(16))
    return obj(("version", 4), ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("Screen Mode Q-Links", obj(("version", 4), ("map", entries))),
               ("Program Mode Q-Links", program))


def main():
    os.makedirs(OUT, exist_ok=True)
    for f in os.listdir(OUT):
        if f.endswith((".png", ".json")):
            os.remove(os.path.join(OUT, f))
    make_art()
    with open(os.path.join(OUT, "TUI.json"), "w") as f:
        f.write(dump_json(build_tui()) + "\n")
    with open(os.path.join(OUT, "Q-Links.json"), "w") as f:
        f.write(dump_json(build_qlinks()) + "\n")
    print("make_skin: wrote %s" % OUT)


if __name__ == "__main__":
    main()
