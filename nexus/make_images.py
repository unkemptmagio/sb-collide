# make_images.py: Nexus gallery images for SBCollide (drawn diagrams, no game assets). python make_images.py -> images/*.png
# Colours: dark chart surface + two validated series hues (dataviz reference palette, dark column):
# orange = overlap / clipping, blue = SBCollide's correction. Text in text inks, never series colours.
import os
from PIL import Image, ImageDraw, ImageFont, ImageChops

W, H, SS = 1920, 1080, 2                      # drawn at 2x, downscaled: smooth edges
BG, INK, INK2, MUTED = "#14171c", "#f0efec", "#c3c2b7", "#3a3f48"
ORANGE, BLUE = "#d95926", "#3987e5"
A_FILL, B_FILL = "#c9c6bd", "#7d838e"         # the two bodies: light and dark neutral
FONTS = "C:/Windows/Fonts/"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "images")


def font(size, bold=False):
    return ImageFont.truetype(FONTS + ("segoeuib.ttf" if bold else "segoeui.ttf"), size * SS)


def canvas():
    im = Image.new("RGB", (W * SS, H * SS), BG)
    return im, ImageDraw.Draw(im)


def S(*v):                                    # scale design coordinates to the 2x canvas
    return [x * SS for x in v]


def capsule(d, p, q, r, fill):
    (x1, y1), (x2, y2) = p, q
    d.line(S(x1, y1, x2, y2), fill=fill, width=int(2 * r * SS))
    for x, y in (p, q):
        d.ellipse(S(x - r, y - r, x + r, y + r), fill=fill)


def text(d, xy, s, f, fill=INK, anchor="mm"):
    d.text(S(*xy), s, font=f, fill=fill, anchor=anchor)


def figure(d, x, y, face, lean=0.0, reach=None, fill=255, k=0.72):
    """side-view capsule person standing at (x, y=feet), k = size; face=+1 looks right; lean in px at the head; reach=(hx, hy)"""
    hip = (x, y - 230 * k); neck = (x + lean, y - 470 * k); head = (x + lean * 1.25 + 8 * face * k, y - 535 * k)
    capsule(d, (x - 18 * k, y), hip, 22 * k, fill); capsule(d, (x + 18 * k, y), hip, 22 * k, fill)   # legs
    capsule(d, hip, neck, 48 * k, fill)                                                              # torso
    d.ellipse(S(head[0] - 44 * k, head[1] - 44 * k, head[0] + 44 * k, head[1] + 44 * k), fill=fill)  # head
    sh = (neck[0] + 6 * face * k, neck[1] + 25 * k)
    hand = reach or (sh[0] + 40 * face * k, sh[1] + 200 * k)
    el = ((sh[0] + hand[0]) / 2 + 10 * face * k, (sh[1] + hand[1]) / 2 + 30 * k)
    capsule(d, sh, el, 17 * k, fill); capsule(d, el, hand, 14 * k, fill)                             # arm
    return hand


def bodies(size, draw_a, draw_b, overlap=True):
    """two figures as masks: A light, B dark, overlap orange"""
    ma, mb = Image.new("L", size, 0), Image.new("L", size, 0)
    draw_a(ImageDraw.Draw(ma)); draw_b(ImageDraw.Draw(mb))
    layer = Image.new("RGB", size, BG)
    layer.paste(Image.new("RGB", size, B_FILL), mask=mb)
    layer.paste(Image.new("RGB", size, A_FILL), mask=ma)
    if overlap:
        layer.paste(Image.new("RGB", size, ORANGE), mask=ImageChops.multiply(ma, mb))
    return layer, ImageChops.lighter(ma, mb)


def save(im, name):
    os.makedirs(OUT, exist_ok=True)
    im.resize((W, H), Image.LANCZOS).save(os.path.join(OUT, name), optimize=True)


def main_image():
    im, d = canvas()
    text(d, (960, 150), "SBCollide", font(150, True))
    text(d, (960, 265), "Live body collision for Stellar Blade scenes", font(52), INK2)
    for i, (label, fixed) in enumerate((("Without", False), ("With SBCollide", True))):
        ox = 250 + i * 780                                        # panel left edge (design px)
        d.rounded_rectangle(S(ox, 340, ox + 640, 1000), radius=28 * SS, outline=MUTED, width=3 * SS)
        text(d, (ox + 320, 395), label, font(46, True), BLUE if fixed else INK)
        floor = 950
        if fixed:   # partner stands back, his hand rests on her side; she leans away a little
            da = lambda g: figure(g, ox + 250, floor, +1, lean=-10, fill=255)
            db = lambda g: figure(g, ox + 400, floor, -1, reach=(ox + 296, floor - 240), fill=255)
        else:       # partner stands inside her: chest and hand sink into her body
            da = lambda g: figure(g, ox + 270, floor, +1, fill=255)
            db = lambda g: figure(g, ox + 320, floor, -1, reach=(ox + 240, floor - 240), fill=255)
        size = im.size
        layer, mask = bodies(size, lambda g: da(_Scaled(g)), lambda g: db(_Scaled(g)), overlap=not fixed)
        im.paste(layer, mask=mask)
        if fixed:
            cx, cy = ox + 296, floor - 240
            d.ellipse(S(cx - 30, cy - 30, cx + 30, cy + 30), outline=BLUE, width=6 * SS)
            text(d, (ox + 320, 470), "touching, not passing through", font(30), INK2)
        else:
            text(d, (ox + 320, 470), "hand and chest sink in", font(30), INK2)
    save(im, "01_main.png")


class _Scaled:
    """ImageDraw proxy so figure() can draw into a mask with the same S() scaling"""
    def __init__(self, g): self.g = g
    def line(self, *a, **k): return self.g.line(*a, **k)
    def ellipse(self, *a, **k): k["fill"] = 255; return self.g.ellipse(*a, **k)


def how_image():
    im, d = canvas()
    text(d, (960, 120), "What SBCollide does", font(84, True))
    cols = [("Soft parts give way", "Chest, hips and thighs squash a little", "when pressed, then spring back."),
            ("Bodies make room", "Both characters lean or bend just", "enough to stop clipping."),
            ("Touches stay touches", "Hands keep holding what they hold,", "feet stay on the floor.")]
    for i, (h, l1, l2) in enumerate(cols):
        cx = 330 + i * 630
        d.rounded_rectangle(S(cx - 280, 220, cx + 280, 1000), radius=28 * SS, outline=MUTED, width=3 * SS)
        text(d, (cx, 290), h, font(46, True))
        text(d, (cx, 880), l1, font(30), INK2); text(d, (cx, 925), l2, font(30), INK2)
    # 1: a soft sphere flattened by a pressing hand (ghost = its round rest shape)
    cx, cy = 330, 580
    d.ellipse(S(cx - 150, cy - 150, cx + 150, cy + 150), outline=MUTED, width=4 * SS)
    d.ellipse(S(cx - 165, cy - 150, cx + 105, cy + 150), fill=A_FILL)
    capsule(d, (cx + 230, cy - 120), (cx + 128, cy), 34, B_FILL)
    d.line(S(cx + 175, cy - 210, cx + 120, cy - 150), fill=BLUE, width=7 * SS)
    d.polygon(S(cx + 108, cy - 136, cx + 104, cy - 172, cx + 136, cy - 152), fill=BLUE)
    text(d, (cx, 790), "the game's own jiggle physics", font(28), INK2)
    # 2: two torsos; the ghost shows the clipping pose, the solid pair after the lean
    cx = 960
    capsule(d, (cx - 40, 720), (cx + 25, 470), 52, MUTED)           # ghost: her torso before, inside his
    capsule(d, (cx + 95, 720), (cx + 80, 460), 52, B_FILL)            # his torso
    capsule(d, (cx - 40, 720), (cx - 105, 480), 52, A_FILL)           # her torso, leaned away
    d.arc(S(cx - 40 - 300, 720 - 300, cx - 40 + 300, 720 + 300), start=255, end=270, fill=BLUE, width=7 * SS)   # lean angle about the hip
    text(d, (cx - 175, 395), "leans away", font(28), BLUE)
    text(d, (cx, 815), "grey: where she was", font(28), INK2)
    # 3: an arm whose hand stays pinned on a surface while the elbow swings out; a planted foot
    cx = 1590
    d.line(S(cx - 200, 700, cx + 200, 700), fill=MUTED, width=5 * SS)        # surface the hand rests on
    sh, hand = (cx - 140, 420), (cx + 60, 690)
    capsule(d, sh, (cx - 120, 600), 22, MUTED)                                # elbow before (ghost)
    capsule(d, (cx - 120, 600), hand, 18, MUTED)
    capsule(d, sh, (cx - 10, 520), 22, A_FILL); capsule(d, (cx - 10, 520), hand, 18, A_FILL)
    d.ellipse(S(hand[0] - 26, hand[1] - 26, hand[0] + 26, hand[1] + 26), outline=BLUE, width=6 * SS)
    text(d, (cx + 95, 655), "stays put", font(28), BLUE, anchor="lm")
    text(d, (cx - 20, 780), "elbow moves out of the way", font(28), INK2)
    save(im, "02_how_it_works.png")


def results_image():
    im, d = canvas()
    anim, coll = 128441, 59440
    text(d, (960, 170), "About half the body overlap", font(92, True))
    text(d, (960, 270), "Measured on 253 scenes from the Skyrim Port packs", font(40), INK2)
    x0, x1 = 520, 1640                                               # bar axis (value 0 .. anim)
    for i, (label, v, col) in enumerate((("Animation alone", anim, ORANGE), ("With SBCollide", coll, BLUE))):
        y = 470 + i * 220
        text(d, (x0 - 30, y + 45), label, font(42, True), INK, anchor="rm")
        x = x0 + (x1 - x0) * v / anim
        d.rounded_rectangle(S(x0, y, x, y + 90), radius=8 * SS, fill=col)
        text(d, (x + 30, y + 45), f"{v:,}", font(40), INK, anchor="lm")
    d.line(S(x0, 440, x0, 800), fill=MUTED, width=3 * SS)           # baseline
    text(d, (960, 900), "Total body overlap across all scenes (lower is better). 54% less with SBCollide;", font(32), INK2)
    text(d, (960, 950), "about 1 scene in 7 does not improve.", font(32), INK2)
    save(im, "03_results.png")


if __name__ == "__main__":
    main_image(); how_image(); results_image(); print("images ->", OUT)
