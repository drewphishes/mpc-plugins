#!/usr/bin/env python3
"""Generate the hand-written MPC skin for Drum Lab (Milestone 2 test UI; the designed UI is Milestone 5).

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
GR_RED = "ffd9643a"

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
    a, c = rgba(AMBER), rgba(CREAM)

    # Film strips for plugin-driven displays. The MPC redraws a film-strip Knob when the plugin
    # reports a change (audioMasterAutomate); frames are stacked top to bottom, frame 0 = value 0.
    # Keep each strip under 12288 px tall.
    def meter_strip(fname, mw, mh, frames, colours=None):
        strip = Image.new("RGBA", (mw, mh * frames), (0, 0, 0, 0))
        segs = list(range(4, mh, 6))
        d = ImageDraw.Draw(strip)
        for k in range(frames):
            lit_from = mh - int(round(mh * k / (frames - 1)))     # pixels at or below this are lit
            oy = k * mh
            d.rectangle([0, oy, mw - 1, oy + mh - 1], fill=rgba(PANEL))
            for y in segs:
                t = 1.0 - y / mh
                if y >= lit_from:
                    col = colours(t) if colours else \
                        tuple(int(a[i] + (c[i] - a[i]) * max(0.0, t - 0.75) * 4) for i in range(3)) + (255,)
                else:
                    col = rgba(PANEL_EDGE)
                d.rectangle([3, oy + y, mw - 4, oy + y + 3], fill=col)
        save(strip, fname)
    meter_strip("meter_strip.png", 26, 290, 41)                 # 60 dB in 1.5 dB steps
    meter_strip("gr_strip.png", 26, 290, 41,                    # 24 dB of gain reduction in 0.6 dB steps (<= 12288 px)
                colours=lambda t: rgba(GR_RED))

    lamp = Image.new("RGBA", (24, 48), (0, 0, 0, 0))
    d = ImageDraw.Draw(lamp)
    d.ellipse([3, 3, 20, 20], fill=rgba(PANEL_EDGE))
    d.ellipse([3, 27, 20, 44], fill=rgba(AMBER))
    save(lamp, "lamp_strip.png")

    # Swap button (44 x 56): two arrows. One image for both states: every tap is one swap.
    img = Image.new("RGBA", (44, 56), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, 43, 55], radius=8, fill=rgba(PANEL_EDGE))
    f = rgba(CREAM)
    d.line([10, 21, 34, 21], fill=f, width=3); d.polygon([(34, 15), (40, 21), (34, 27)], fill=f)
    d.line([10, 35, 34, 35], fill=f, width=3); d.polygon([(10, 29), (4, 35), (10, 41)], fill=f)
    save(img, "swap.png")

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


def strip(name, handle, bounds, image, frames):
    """A display-only film strip (Knob widget, no actions) that follows a plugin-driven parameter."""
    data = obj(("version", 5), ("knobType", "FilmStrip"), ("filmStrip", image), ("numFrames", frames),
               ("invert", False), ("dragOrientation", "Vertical"), ("handleName", handle))
    return entry(name, "Knob", data, bounds, "No", "Show", "Always")


def swap_button(name, handle, bounds):
    # Same image in both states: the button flips On/Off on every tap (each flip is one swap).
    data = obj(("version", 2), ("onImage", "swap.png"), ("offImage", "swap.png"), ("buttonId", 1),
               ("numButtonsInGroup", 1), ("handleName", handle), ("gestureBehaviour", "Instant"))
    return entry(name, "Button", data, bounds, "No", "Show", "Always")


# ---------------------------------------------------------------------------------------------
# Tabs
# ---------------------------------------------------------------------------------------------
ROWS = gen_ui.SLOT_Y
SW, SH = gen_ui.SLOT_W, gen_ui.SLOT_H
COL_QLINK = ["%d 30 %d 590" % (x + 10, SW - 20) for x in gen_ui.SLOT_X]   # one highlight per column of four


def col_slot(c, r):
    return "%d %d %d %d" % (gen_ui.SLOT_X[c], ROWS[r], SW, SH)


# Which component a parameter gets on a grid page: bools are toggles, bipolar ranges (gain, tone,
# trim) get the centre-out knob, everything else (including choices, stepped by replacementStrings)
# the plain knob.
BIPOLAR = {"A Tone", "B Tone", "A Trim", "B Trim", "Input", "Low Gain", "LoMid Gain", "HiMid Gain", "High Gain"}


def comp_for(name):
    if PARAMS[name]["kind"] == "bool":
        return "toggle"
    return "knobBi" if name in BIPOLAR else "knobUni"


def main_tab():
    c = [panel("left panel", "12 36 300 580"),
         text("title", "dBerg  DRUM LAB", "24 0 420 36", CREAM, 30, "Bold"),
         text("subtitle", "M2 core DSP build", "440 0 300 36", MUTED, 22)]
    for r, nm in enumerate(MAIN_COL0):
        c.append(slot(nm, comp_for(nm), P(nm), col_slot(0, r)))

    # In / out meters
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

    # Modified lamp and compressor gain reduction
    c.append(panel("status panel", "676 36 290 400"))
    c.append(strip("modified", P("Modified"), "694 50 24 24", "lamp_strip.png", 2))
    c.append(text("modified lbl", "MODIFIED", "728 44 220 36", CREAM, 24, "SemiBold"))
    c.append(strip("gr", P("Comp GR"), "700 110 26 290", "gr_strip.png", 41))
    c.append(text("gr lbl", "COMP GR", "742 110 200 30", MUTED, 22, "SemiBold"))
    c.append(value_label("gr val", P("Comp GR"), "742 144 200 34", CREAM, 26))
    c.append(text("gr hint", "0 dB at the top,", "742 330 210 26", MUTED, 18))
    c.append(text("gr hint2", "24 dB at the bottom", "742 354 210 26", MUTED, 18))

    # Order strip: 5 slots of 84 px, 4 swap buttons in 50 px gaps: x 338 .. 958.
    c.append(panel("chain panel", "330 452 636 164"))
    c.append(text("chain", "SIGNAL CHAIN   (tap a swap button)", "346 456 600 34", MUTED, 22, "SemiBold"))
    x, y = 338, 506
    for s_ in range(5):
        c.append(panel("slot bg %d" % s_, "%d %d 84 64" % (x, y), PANEL_EDGE))
        c.append(value_label("slot %d" % (s_ + 1), P("Slot %d" % (s_ + 1)), "%d %d 84 64" % (x, y), CREAM, 22,
                             "SemiBold", "horizontallyCentred verticallyCentred"))
        x += 84
        if s_ < 4:
            c.append(swap_button("swap %d" % (s_ + 1), P("Swap %d-%d" % (s_ + 1, s_ + 2)), "%d %d 44 56" % (x + 3, y + 4)))
            x += 50

    # Module macros in the right column
    for r, nm in enumerate(MAIN_COL3):
        c.append(slot(nm, comp_for(nm), P(nm), col_slot(3, r)))
    return component_definition([], c, BG)


def grid_tab(title, columns):
    """A page of up to 16 controls: columns[c][r] is a parameter name or None."""
    c = [text("title", title, "24 0 900 36", CREAM, 30, "Bold")]
    for ci, col in enumerate(columns):
        for r, nm in enumerate(col):
            if nm:
                c.append(slot(nm, comp_for(nm), P(nm), col_slot(ci, r)))
    return component_definition([], c, BG)


MAIN_COL0 = ["Output", "Input", "Mix", "Bypass"]
MAIN_COL3 = ["Sat Amount", "Comp Amount", "EQ Depth", "Chain Order"]
PAGES = [
    ("SAT", "SATURATION", [["Sat On", "Sat Amount", "Routing", "Oversample"],
                           ["A On", "A Type", "A Drive", "A Tone"],
                           ["B On", "B Type", "B Drive", "B Tone"],
                           ["A/B Balance", "Sat Mix", "A Trim", "B Trim"]]),
    ("COMP", "COMPRESSION", [["Comp On", "Comp Amount", "Mode", "Character"],
                             ["Threshold", "Ratio", "Attack", "Release"],
                             ["Knee", "Makeup", "Auto Makeup", "Auto Release"],
                             ["SC HPF", "Stereo Link", "Comp Mix", "Comp GR"]]),
    ("EQ 1", "EQ  -  HP, LOW, LOW MID, HIGH MID", [["EQ On", "EQ Depth", "HP On", "HP Freq"],
                                                  ["Low On", "Low Type", "Low Freq", "Low Gain"],
                                                  ["LoMid On", "LoMid Freq", "LoMid Gain", "LoMid Q"],
                                                  ["HiMid On", "HiMid Freq", "HiMid Gain", "HiMid Q"]]),
    ("EQ 2", "EQ  -  HIGH, LP, SLOPES AND Q", [["High On", "High Type", "High Freq", "High Gain"],
                                              ["LP On", "LP Freq", "LP Slope", "LP Q"],
                                              ["HP Slope", "HP Q", "Low Q", "High Q"],
                                              [None, None, None, None]]),
]


def all_on_screen():
    names = MAIN_COL0 + MAIN_COL3
    for _, _, cols in PAGES:
        for col in cols:
            names += [n for n in col if n]
    return names


def build_tui():
    defs = [("knobUni", gen_ui.knob_component(STYLE, "knob overlay", ("knob_uni.png", 127, 90), 127)),
            ("knobBi", gen_ui.knob_component(STYLE, "knob overlay bipolar", ("knob_bi.png", 127, 90), 127, bipolar=True)),
            ("toggle", gen_ui.toggle_component(STYLE, "knob overlay")),
            ("knob overlay", overlay_component("KnobOverlay", gen_ui.knob_overlay_data(False), BG)),
            ("knob overlay bipolar", overlay_component("KnobOverlay", gen_ui.knob_overlay_data(True), BG))]

    def tab(name, i, comp, bounds=COL_QLINK):
        return obj(("version", 1), ("tabName", name), ("fnKeyIndex", i), ("fnKeySubIndex", 0),
                   ("componentDefinition", comp), ("qlinkBoundsData", list(bounds)))

    # Every bool and choice on screen steps through its own labels on the data wheel and overlay.
    replacements, seen = [], set()
    for nm in all_on_screen():
        p = PARAMS[nm]
        if p["kind"] in ("bool", "choice") and nm not in seen:
            seen.add(nm)
            replacements.append(obj(("key", P(nm)), ("value", list(p["choices"]))))
    tabs = [tab("MAIN", 0, main_tab(), [COL_QLINK[0], COL_QLINK[3]])]   # MAIN: Q-Links only on the outer columns
    for i, (fn, title, cols) in enumerate(PAGES):
        tabs.append(tab(fn, i + 1, grid_tab(title, cols)))
    page = obj(("version", 1),
               ("componentDefinitions", obj(("version", 2), ("importFiles", []),
                                            ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in defs]))),
               ("replacementStrings", replacements),
               ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("tabs", tabs))
    return obj(("pageData", page))


def build_qlinks():
    def columns(cols):
        # Screen column c (top to bottom) on hardware knob column c: Q-Links 13+c, 9+c, 5+c, 1+c.
        m = {q: -1 for q in range(1, 17)}
        for ci, col in enumerate(cols):
            for r, nm in enumerate(col):
                if nm:
                    m[(13, 9, 5, 1)[r] + ci] = idx(nm)
        return Obj(("Q-Link %d" % q, m[q]) for q in range(1, 17))

    entries = [obj(("Tab", 1), ("SubTab", 1), ("Bank Direction", "Column"),
                   ("Q-Links", columns([MAIN_COL0, [None] * 4, [None] * 4, MAIN_COL3])))]
    for i, (_, _, cols) in enumerate(PAGES):
        entries.append(obj(("Tab", i + 2), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", columns(cols))))
    prog = ["Output", "Input", "Mix", "Bypass", "Sat Amount", "Comp Amount", "EQ Depth"]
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
