# Draws the MeshRTS boot-splash art and writes it to examples/companion_radio/ui-core/Pinup.h:
#   - the animation: 7 frames, 66x122, 1 bit a pixel -- a close-up torso (lips, curly hair), hands lifting
#     the top from the hips up past a lace bra; e-ink shows them as partial refreshes, ~0.4 s apiece
#   - "MeshRTS" in Segoe Print Bold, rasterised (C:/Windows/Fonts/segoeprb.ttf)
# Run after changing anything below:  python solo/wio-tracker-l1-eink/make_splash_art.py [preview_dir]
# Needs Pillow. Shapes are in a 132 x 244 canvas (2 units a pixel), supersampled 4x, then thresholded.
from PIL import Image, ImageDraw
import math
W, H, S = 66, 122, 4
k = S / 2                                    # canvas units: 132 x 244
C = 66
def pts(p): return [(x*k, y*k) for x, y in p]
def mirror(R): return R + [(2*C - x, y) for x, y in reversed(R)]
R = [(C+9,24),(C+20,28),(C+36,34),(C+44,46),(C+43,62),(C+46,76),(C+45,92),(C+39,104),(C+31,116),(C+26,128),(C+24,140),
     (C+25,152),(C+29,166),(C+35,182),(C+40,198),(C+43,214),(C+44,244)]
BODY = mirror(R)
def limb(d, p0, p1, w0, w1, ink=True):
    a = math.atan2(p1[1]-p0[1], p1[0]-p0[0]); nx, ny = -math.sin(a), math.cos(a)
    for pad, f in ((2.2, 0), (0, 255)):
        q = [(p0[0]+nx*(w0+pad), p0[1]+ny*(w0+pad)), (p1[0]+nx*(w1+pad), p1[1]+ny*(w1+pad)),
             (p1[0]-nx*(w1+pad), p1[1]-ny*(w1+pad)), (p0[0]-nx*(w0+pad), p0[1]-ny*(w0+pad))]
        d.polygon(pts(q), fill=f)
        for (x, y), w in ((p0, w0), (p1, w1)): d.ellipse(pts([(x-w-pad, y-w-pad), (x+w+pad, y+w+pad)]), fill=f)
STYLE = "curls"
HANDS = "fingers"
def wave(d, x0, y0, y1, w0, w1, side, amp=3, n=4):
    """A wavy lock: from (x0, y0) down to y1, width w0 -> w1, bulging out to `side`."""
    L, Rr = [], []
    for i in range(n * 4 + 1):
        t = i / (n * 4); y = y0 + (y1 - y0) * t; w = w0 + (w1 - w0) * t
        off = amp * math.sin(t * n * math.pi)
        x = x0 + side * (t * 8) + off
        L.append((x - w / 2, y)); Rr.append((x + w / 2, y))
    d.polygon(pts(L + Rr[::-1]), fill=0)
def hair(d, style):
    if style == "long":
        for side in (-1, 1):
            d.polygon(pts([(C+side*16,0),(C+side*22,4),(C+side*30,30),(C+side*36,62),(C+side*32,74),(C+side*26,58),(C+side*20,30),(C+side*17,12)]), fill=0)
    elif style == "side_swept":     # all of it over one shoulder in loose waves, a strand on the other side
        d.polygon(pts([(C+15,0),(C+26,0),(C+30,8),(C+22,12),(C+17,10)]), fill=0)
        for dx, w0, w1 in ((20, 12, 8), (28, 10, 6), (14, 8, 4)):
            wave(d, C + dx, 2, 92 - dx, w0, w1, 1, amp=3.2, n=3)
        wave(d, C - 17, 0, 30, 6, 2, -1, amp=1.5, n=2)
    elif style == "bob":            # chin-length bob, ends flipped out
        for side in (-1, 1):
            d.polygon(pts([(C+side*15,0),(C+side*26,0),(C+side*30,14),(C+side*34,26),(C+side*28,28),(C+side*22,24),(C+side*16,12)]), fill=0)
    elif style == "curls":          # big curly volume to below the shoulders
        for side in (-1, 1):
            for cx, cy, r in ((18,2,7),(24,10,8),(28,22,8),(30,34,8),(32,46,7),(30,58,7),(26,68,6),(22,16,6),(24,40,6)):
                d.ellipse(pts([(C+side*cx-r, cy-r), (C+side*cx+r, cy+r)]), fill=0)
            for cx, cy, r in ((26,22,2),(30,46,2),(24,62,2)):
                d.ellipse(pts([(C+side*cx-r, cy-r), (C+side*cx+r, cy+r)]), fill=255)
    elif style == "braids":         # two braids over the chest
        for side in (-1, 1):
            d.polygon(pts([(C+side*15,0),(C+side*22,0),(C+side*24,10),(C+side*18,14)]), fill=0)
            for i in range(9):
                y = 12 + i * 8; x = C + side * (22 + i * 0.4); r = 5.5 - i * 0.3
                d.ellipse(pts([(x - r - (i % 2), y - 4.5), (x + r - (i % 2), y + 4.5)]), fill=0)
                d.line(pts([(x - r + 2, y + 1), (x + r - 2, y - 2)]), fill=255, width=int(0.8*k))
            y = 12 + 9 * 8; x = C + side * 26
            d.rectangle(pts([(x-3, y-6), (x+3, y-3)]), fill=0)
            d.polygon(pts([(x-4, y-3), (x+4, y-3), (x+side*2, y+8)]), fill=0)
    elif style == "ponytail":       # pulled back, a high ponytail falling over one shoulder
        for side in (-1, 1):
            d.polygon(pts([(C+side*15,0),(C+side*21,0),(C+side*19,10),(C+side*16,8)]), fill=0)
        d.polygon(pts([(C+20,0),(C+30,0),(C+34,16),(C+36,36),(C+34,56),(C+30,72),(C+28,60),(C+28,40),(C+26,20)]), fill=0)
        d.line(pts([(C+31,12),(C+33,40)]), fill=255, width=int(0.8*k))
def frame(hem, ):
    out = Image.new("L", (W*S, H*S), 255); d = ImageDraw.Draw(out)
    d.polygon(pts(BODY), fill=255)
    # lips and chin at the top edge, a little smirk

    # skin details
    d.ellipse(pts([(C-2,180),(C+2,188)]), fill=0)                                            # belly button
    d.line(pts([(C,126),(C,168)]), fill=0, width=int(0.9*k))
    d.line(pts([(C-26,186),(C-14,206)]), fill=0, width=int(1.3*k)); d.line(pts([(C+26,186),(C+14,206)]), fill=0, width=int(1.3*k))
    # low-rise, high-cut bottoms
    # matching lace bikini bottoms, low on the hips: outlined, lace dots, scalloped waistband, side ties
    bot = [(C-38,210),(C-20,214),(C,216),(C+20,214),(C+38,210),(C+30,226),(C+18,244),(C-18,244),(C-30,226)]
    d.polygon(pts(bot), fill=255); d.line(pts(bot + [bot[0]]), fill=0, width=int(2*k))
    for yy in range(222, 244, 5):
        for xx in range(C - 30, C + 31, 5):
            if abs(xx - C) < 34 - (yy - 212) * 0.7: d.ellipse(pts([(xx-1.1, yy-1.1), (xx+1.1, yy+1.1)]), fill=0)
    for i in range(9):
        x = C - 36 + i * 9; y = 212 + (2 if abs(x - C) < 22 else 0)
        d.arc(pts([(x-4, y-1), (x+4, y+5)]), 0, 180, fill=0, width=int(1.3*k))
    for side in (-1, 1):
        d.line(pts([(C+side*38,210),(C+side*43,206)]), fill=0, width=int(1.8*k))                  # side strings
        d.ellipse(pts([(C+side*37-3,212),(C+side*37+3,218)]), fill=255, outline=0, width=int(1.3*k))   # bow
        d.line(pts([(C+side*37,218),(C+side*35,228)]), fill=0, width=int(1.3*k))
    # the top: clinging, dithered down to the hem under a scoop neckline; each breast rounded out with a
    # lighter highlight, a contour and (while covered) a shadow underneath
    NECK = [(C-36,26),(C-26,34),(C-14,46),(C,51),(C+14,46),(C+26,34),(C+36,26)]
    mask = Image.new("L", out.size, 0); dm = ImageDraw.Draw(mask)
    dm.polygon(pts(BODY), fill=255); dm.polygon(pts(NECK + [(C+40,0),(C-40,0)]), fill=0)
    dm.rectangle([0, hem*k, W*S, H*S], fill=0)
    hl = Image.new("L", out.size, 0); dh = ImageDraw.Draw(hl)
    for side in (-1, 1):
        cx = C + side * 18
        dh.ellipse(pts([(cx - 11 - side*3, 62), (cx + 9 - side*3, 84)]), fill=255)
    px, mp, hp = out.load(), mask.load(), hl.load()
    for y in range(H*S):
        for x in range(W*S):
            if mp[x, y]:
                gx, gy = x // S, y // S
                px[x, y] = 0 if ((gx % 2 == 0 and gy % 2 == 0) if hp[x, y] else ((gx + gy) % 2 == 0)) else 255
    d.line(pts(NECK), fill=0, width=int(1.8*k))                                                    # neckline
    d.line(pts([(C,51),(C,59)]), fill=0, width=int(1.5*k))                                         # cleavage
    for side in (-1, 1):
        cx = C + side * 18
        box = pts([(cx-21, 54), (cx+21, 102)])
        if hem > 66:   # outer curve of each breast through the top
            d.arc(box, 190 if side < 0 else 270, 270 if side < 0 else 350, fill=255, width=int(3.2*k))
            d.arc(box, 192 if side < 0 else 272, 268 if side < 0 else 348, fill=0, width=int(1.6*k))
        if hem > 100:  # a hint through the fabric, just below the highlight
            nx, ny = cx + side * 1, 79
            d.ellipse(pts([(nx-3, ny-3), (nx+3, ny+3)]), fill=255)
            d.ellipse(pts([(nx-1.8, ny-1.8), (nx+1.8, ny+1.8)]), fill=0)
        if hem > 106:  # shadow where the top pulls under each breast
            d.arc(box, 25, 155, fill=0, width=int(2.6*k))
    d.line(pts(BODY + [BODY[0]]), fill=0, width=int(2.2*k))
    lay = Image.new("L", out.size, 255); b = ImageDraw.Draw(lay)
    # bra: lace cups (outlined, a sparse lace dot pattern), a lace scallop edge and the centre gore
    for side in (-1, 1):
        cx = C + side * 18
        box = pts([(cx-21, 56), (cx+21, 104)])
        b.chord(box, 0, 180, fill=170)
        b.arc(box, 0, 180, fill=0, width=int(2.4*k))
        for yy in range(84, 102, 5):
            for xx in range(cx - 18, cx + 19, 5):
                if ((xx - cx) / 21) ** 2 + ((yy - 80) / 24) ** 2 < 0.85: b.ellipse(pts([(xx-1.1, yy-1.1), (xx+1.1, yy+1.1)]), fill=0)
        for i in range(7):
            ang = math.radians(8 + i * 27); x = cx + 21*math.cos(ang); y = 80 + 24*math.sin(ang)
            b.arc(pts([(x-3, y-1), (x+3, y+5)]), 0, 180, fill=0, width=int(1.4*k))
    b.polygon(pts([(C-4,82),(C+4,82),(C+2,96),(C-2,96)]), fill=0)
    cut = Image.new("L", out.size, 0); ImageDraw.Draw(cut).rectangle([0, (hem + 2) * k, W*S, H*S], fill=255)
    out.paste(Image.eval(lay, lambda v: 0 if v < 100 else 255), (0, 0), Image.composite(Image.eval(lay, lambda v: 0 if v == 255 else 255), Image.new("L", out.size, 0), cut))
    d.line(pts([(C-44,hem),(C,hem+3),(C+44,hem)]), fill=0, width=int(2.2*k))                 # hem
    for i in range(1, 1 + (196 - hem) // 26):
        y = hem - i * 5; d.arc(pts([(C-30,y-5),(C+30,y+3)]), 20, 160, fill=0, width=int(1.4*k))
    face = [(C-16,0),(C+16,0),(C+15,8),(C+9,16),(C,19),(C-9,16),(C-15,8)]
    d.polygon(pts(face), fill=255); d.line(pts(face[1:] + [face[0]][:0]), fill=0, width=int(2*k))
    d.polygon(pts([(C-9,6),(C-3,4),(C,5),(C+3,4),(C+10,5),(C+5,10),(C-4,10)]), fill=0)      # lips
    d.line(pts([(C-8,6.6),(C+10,5.6)]), fill=255, width=int(0.9*k))                          # parted, smirking up at one side
    d.line(pts([(C-6,16),(C-8,24)]), fill=0, width=int(1.6*k)); d.line(pts([(C+6,16),(C+8,24)]), fill=0, width=int(1.6*k))   # neck
    hair(d, STYLE)
    # arms: shoulder -> elbow out -> hand on the hem
    for side in (-1, 1):
        sh, hx = (C + side*40, 40), C + side*26
        el = (C + side*58, min(hem + 30, 178))
        limb(d, sh, el, 7, 5); limb(d, el, (hx, hem), 5, 3.5)
        if HANDS == "fist":
            d.ellipse(pts([(hx-7, hem-6), (hx+7, hem+6)]), fill=255, outline=0, width=int(2*k))
            d.line(pts([(hx-4, hem-1), (hx+4, hem-1)]), fill=0, width=int(1*k))
        else:   # back of the hand below the hem, three fingers curled over it, the thumb tucked in on the inner side
            back = [(hx-6, hem+9), (hx+6, hem+9), (hx+7, hem+2), (hx-7, hem+2)]
            d.polygon(pts(back), fill=255); d.line(pts(back + [back[0]]), fill=0, width=int(1.8*k))
            for j in range(3):
                fx = hx - 6 + j * 4.3
                d.rounded_rectangle(pts([(fx, hem-6), (fx+4.3, hem+3)]), radius=2*k, fill=255, outline=0, width=int(1.6*k))
            tx = hx - side * 8
            d.rounded_rectangle(pts([(min(tx, tx - side*5), hem-1), (max(tx, tx - side*5), hem+5)]), radius=2*k, fill=255, outline=0, width=int(1.6*k))
    return out.resize((W, H), Image.LANCZOS).point(lambda v: 0 if v < 140 else 255).convert("1")

HEMS = [204, 180, 156, 132, 110, 90, 70]          # the top's hem, one per frame (canvas units)
WORD, WORD_FONT, WORD_MAX = "MeshRTS", "C:/Windows/Fonts/segoeprb.ttf", (150, 30)


def word_bitmap():
    from PIL import ImageFont
    for size in range(40, 8, -1):
        f = ImageFont.truetype(WORD_FONT, size)
        im = Image.new("L", (400, 100), 0); ImageDraw.Draw(im).text((20, 20), WORD, font=f, fill=255)
        im = im.crop(im.getbbox())
        if im.width <= WORD_MAX[0] and im.height <= WORD_MAX[1]:
            return im.point(lambda v: 255 if v > 120 else 0).convert("1")


def rows(im, ink):
    bpr = (im.width + 7) // 8; out = []
    for y in range(im.height):
        b = bytearray(bpr)
        for x in range(im.width):
            if ink(im.getpixel((x, y))): b[x // 8] |= 0x80 >> (x % 8)
        out.append("  " + ", ".join(f"0x{v:02x}" for v in b) + ",")
    return bpr, out


if __name__ == "__main__":
    import sys
    from pathlib import Path
    frames = [frame(h) for h in HEMS]
    word = word_bitmap()
    if len(sys.argv) > 1:
        d = Path(sys.argv[1]); d.mkdir(parents=True, exist_ok=True)
        for i, f in enumerate(frames): f.save(d / f"frame_{i}.png")
        word.save(d / "word.png")
    bpr, _ = rows(frames[0], lambda v: not v)
    frame_rows = []
    for i, f in enumerate(frames):
        frame_rows.append(f"  // frame {i}")
        frame_rows += rows(f, lambda v: not v)[1]          # frames: black (0) is ink
    wbpr, wrows = rows(word, lambda v: v)                   # word: white (255) is ink
    out = Path(__file__).resolve().parents[2] / "examples/companion_radio/ui-core/Pinup.h"
    n = len(frames)
    out.write_text(f"""#pragma once
// MeshRTS boot-splash art. Generated by solo/wio-tracker-l1-eink/make_splash_art.py -- edit there, not these bytes.
// FRAMES: {n} frames of {W}x{H}, 1 bit a pixel, MSB first, {bpr} bytes a row ({n * bpr * H} B).
// WORD: "{WORD}" in Segoe Print Bold, {word.width}x{word.height} ({wbpr * word.height} B).
#include <stdint.h>

namespace pinup {{
static const int W = {W}, H = {H}, BPR = {bpr}, FRAMES = {n};
static const uint8_t BITS[] = {{
""" + "\n".join(frame_rows) + f"""
}};
static inline bool inked(int f, int x, int y) {{ return BITS[(f * H + y) * BPR + x / 8] & (0x80 >> (x % 8)); }}

static const int WORD_W = {word.width}, WORD_H = {word.height}, WORD_BPR = {wbpr};
static const uint8_t WORD_BITS[] = {{
""" + "\n".join(wrows) + """
};
static inline bool wordInked(int x, int y) { return WORD_BITS[y * WORD_BPR + x / 8] & (0x80 >> (x % 8)); }
}  // namespace pinup
""", newline="\n")
    print(f"{out}: {n} frames {W}x{H}, word {word.width}x{word.height}")
