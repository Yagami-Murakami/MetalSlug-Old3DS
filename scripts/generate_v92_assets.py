#!/usr/bin/env python3
"""
Generate original arcade pixel-art assets for Metal Slug Native V9.2 (Old 3DS):
- Decorative top-screen bezels (400x240): default & tactical alt
- HOME Menu icon candidates (48x48 + preview sheet + simulated 24x24)
- HOME Menu banner candidates (256x128 + preview sheet)
- Safe short banner WAVs (22050 Hz, 16-bit signed mono PCM): silent & arcade chime
- Tex3DS .t3s atlas sources for bezel packing
"""

import math
import os
import struct
import wave
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_DIR = os.path.join(ROOT, "assets", "v9.2")
VAR_DIR = os.path.join(OUT_DIR, "variations")
OPT_AUD_DIR = os.path.join(OUT_DIR, "banner_audio_optional")
T3S_DIR = os.path.join(OUT_DIR, "t3s")

for d in (OUT_DIR, VAR_DIR, OPT_AUD_DIR, T3S_DIR):
    os.makedirs(d, exist_ok=True)


# Crisp 5x7 arcade bitmap font (clean pixel grid, zero anti-aliasing blur)
FONT_5X7 = {
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "B": ["11110", "10001", "10001", "11110", "10001", "10001", "11110"],
    "C": ["01111", "10000", "10000", "10000", "10000", "10000", "01111"],
    "D": ["11110", "10001", "10001", "10001", "10001", "10001", "11110"],
    "E": ["11111", "10000", "10000", "11110", "10000", "10000", "11111"],
    "F": ["11111", "10000", "10000", "11110", "10000", "10000", "10000"],
    "G": ["01111", "10000", "10000", "10111", "10001", "10001", "01110"],
    "H": ["10001", "10001", "10001", "11111", "10001", "10001", "10001"],
    "I": ["11111", "00100", "00100", "00100", "00100", "00100", "11111"],
    "K": ["10001", "10010", "10100", "11000", "10100", "10010", "10001"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "M": ["10001", "11011", "10101", "10101", "10001", "10001", "10001"],
    "N": ["10001", "11001", "10101", "10011", "10001", "10001", "10001"],
    "O": ["01110", "10001", "10001", "10001", "10001", "10001", "01110"],
    "P": ["11110", "10001", "10001", "11110", "10000", "10000", "10000"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "S": ["01111", "10000", "10000", "01110", "00001", "00001", "11110"],
    "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    "U": ["10001", "10001", "10001", "10001", "10001", "10001", "01110"],
    "V": ["10001", "10001", "10001", "10001", "10001", "01010", "00100"],
    "W": ["10001", "10001", "10001", "10101", "10101", "11011", "10001"],
    "X": ["10001", "10001", "01010", "00100", "01010", "10001", "10001"],
    "Y": ["10001", "10001", "01010", "00100", "00100", "00100", "00100"],
    "0": ["01110", "10011", "10101", "10101", "11001", "10001", "01110"],
    "1": ["00100", "01100", "00100", "00100", "00100", "00100", "01110"],
    "2": ["01110", "10001", "00001", "00110", "01000", "10000", "11111"],
    "3": ["11110", "00001", "00001", "01110", "00001", "00001", "11110"],
    "4": ["00010", "00110", "01010", "10010", "11111", "00010", "00010"],
    "5": ["11111", "10000", "10000", "11110", "00001", "00001", "11110"],
    "6": ["01110", "10000", "10000", "11110", "10001", "10001", "01110"],
    "7": ["11111", "00001", "00010", "00100", "01000", "01000", "01000"],
    "8": ["01110", "10001", "10001", "01110", "10001", "10001", "01110"],
    "9": ["01110", "10001", "10001", "01111", "00001", "00001", "01110"],
    "-": ["00000", "00000", "00000", "11111", "00000", "00000", "00000"],
    ".": ["00000", "00000", "00000", "00000", "00000", "01100", "01100"],
    ":": ["00000", "01100", "01100", "00000", "01100", "01100", "00000"],
    "!": ["00100", "00100", "00100", "00100", "00100", "00000", "00100"],
    "/": ["00001", "00010", "00100", "00100", "01000", "10000", "00000"],
    " ": ["00000", "00000", "00000", "00000", "00000", "00000", "00000"],
}

# Compact 3x5 micro bitmap font for 8px tall top/bottom bezel strips
FONT_3X5 = {
    "A": ["010", "101", "111", "101", "101"],
    "B": ["110", "101", "110", "101", "110"],
    "C": ["011", "100", "100", "100", "011"],
    "D": ["110", "101", "101", "101", "110"],
    "E": ["111", "100", "110", "100", "111"],
    "F": ["111", "100", "110", "100", "100"],
    "G": ["011", "100", "101", "101", "011"],
    "H": ["101", "101", "111", "101", "101"],
    "I": ["111", "010", "010", "010", "111"],
    "K": ["101", "101", "110", "101", "101"],
    "L": ["100", "100", "100", "100", "111"],
    "M": ["101", "111", "111", "101", "101"],
    "N": ["101", "111", "111", "111", "101"],
    "O": ["010", "101", "101", "101", "010"],
    "P": ["110", "101", "110", "100", "100"],
    "R": ["110", "101", "110", "101", "101"],
    "S": ["011", "100", "010", "001", "110"],
    "T": ["111", "010", "010", "010", "010"],
    "U": ["101", "101", "101", "101", "111"],
    "V": ["101", "101", "101", "010", "010"],
    "W": ["101", "101", "111", "111", "101"],
    "X": ["101", "101", "010", "101", "101"],
    "Y": ["101", "101", "010", "010", "010"],
    "0": ["111", "101", "101", "101", "111"],
    "1": ["010", "110", "010", "010", "111"],
    "2": ["110", "001", "010", "100", "111"],
    "3": ["110", "001", "010", "001", "110"],
    "4": ["101", "101", "111", "001", "001"],
    "5": ["111", "100", "110", "001", "110"],
    "6": ["011", "100", "111", "101", "111"],
    "7": ["111", "001", "010", "010", "010"],
    "8": ["111", "101", "111", "101", "111"],
    "9": ["111", "101", "111", "001", "110"],
    "-": ["000", "000", "111", "000", "000"],
    ".": ["000", "000", "000", "000", "010"],
    ":": ["000", "010", "000", "010", "000"],
    " ": ["000", "000", "000", "000", "000"],
}


def draw_pixel_text(img, x, y, text, color, scale=1, spacing=1, shadow=None, outline=None,
                    font=FONT_5X7, gradient=None):
    px = img.load()
    w, h = img.size
    gw = len(next(iter(font.values()))[0])
    gh = len(next(iter(font.values())))
    adv = gw * scale + spacing

    def plot(cx, cy, c):
        if 0 <= cx < w and 0 <= cy < h:
            px[cx, cy] = c

    # Optional 1px arcade outline pass
    if outline is not None:
        cur_x = x
        for ch in text.upper():
            glyph = font.get(ch, font[" "])
            for gy, row in enumerate(glyph):
                for gx, bit in enumerate(row):
                    if bit == "1":
                        for sy in range(scale):
                            for sx in range(scale):
                                ox, oy = cur_x + gx * scale + sx, y + gy * scale + sy
                                for dx in (-1, 0, 1):
                                    for dy in (-1, 0, 1):
                                        if dx or dy:
                                            plot(ox + dx, oy + dy, outline)
            cur_x += adv

    # Optional drop shadow pass
    if shadow is not None:
        cur_x = x
        for ch in text.upper():
            glyph = font.get(ch, font[" "])
            for gy, row in enumerate(glyph):
                for gx, bit in enumerate(row):
                    if bit == "1":
                        for sy in range(scale):
                            for sx in range(scale):
                                plot(cur_x + gx * scale + sx + max(1, scale // 2),
                                     y + gy * scale + sy + max(1, scale // 2), shadow)
            cur_x += adv

    # Main fill pass (with optional vertical gradient per glyph row)
    cur_x = x
    for ch in text.upper():
        glyph = font.get(ch, font[" "])
        for gy, row in enumerate(glyph):
            c = gradient[gy] if gradient is not None else color
            for gx, bit in enumerate(row):
                if bit == "1":
                    for sy in range(scale):
                        for sx in range(scale):
                            plot(cur_x + gx * scale + sx, y + gy * scale + sy, c)
        cur_x += adv
    return cur_x - spacing


def text_pixel_width(text, scale=1, spacing=1, font=FONT_5X7):
    gw = len(next(iter(font.values()))[0])
    return len(text) * (gw * scale + spacing) - spacing


def put_px(px, w, h, x, y, col):
    if 0 <= x < w and 0 <= y < h:
        px[x, y] = col


def fill_rect(px, w, h, x0, y0, rw, rh, col):
    for y in range(max(0, y0), min(h, y0 + rh)):
        for x in range(max(0, x0), min(w, x0 + rw)):
            px[x, y] = col


def draw_panel(px, w, h, x0, y0, pw, ph, fill, hi, sh, border):
    fill_rect(px, w, h, x0, y0, pw, ph, fill)
    for x in range(x0, x0 + pw):
        put_px(px, w, h, x, y0, border)
        put_px(px, w, h, x, y0 + ph - 1, border)
        if x0 < x < x0 + pw - 1:
            put_px(px, w, h, x, y0 + 1, hi)
            put_px(px, w, h, x, y0 + ph - 2, sh)
    for y in range(y0, y0 + ph):
        put_px(px, w, h, x0, y, border)
        put_px(px, w, h, x0 + pw - 1, y, border)
        if y0 < y < y0 + ph - 1:
            put_px(px, w, h, x0 + 1, y, hi)
            put_px(px, w, h, x0 + pw - 2, y, sh)


def draw_rivet(px, w, h, cx, cy, hi, mid, dark):
    # 3x3 pixel shaded steel rivet
    fill_rect(px, w, h, cx - 1, cy - 1, 3, 3, mid)
    put_px(px, w, h, cx - 1, cy - 1, hi)
    put_px(px, w, h, cx, cy - 1, hi)
    put_px(px, w, h, cx + 1, cy + 1, dark)
    put_px(px, w, h, cx, cy + 1, dark)
    put_px(px, w, h, cx + 1, cy, dark)


def draw_hazard_band(px, w, h, x0, y0, bw, bh, yellow, yellow_sh, dark, border):
    for y in range(y0, y0 + bh):
        for x in range(x0, x0 + bw):
            if y == y0 or y == y0 + bh - 1 or x == x0 or x == x0 + bw - 1:
                put_px(px, w, h, x, y, border)
            else:
                stripe = ((x - x0 + y - y0) // 4) % 2
                if stripe == 0:
                    put_px(px, w, h, x, y, yellow_sh if y >= y0 + bh - 2 else yellow)
                else:
                    put_px(px, w, h, x, y, dark)


def draw_ammo_cartridge(px, w, h, x0, y0, brass_hi, brass, brass_sh, copper_hi, copper, outline):
    # Horizontal .50 cal arcade cartridge (18x5 px inside 40px pillar)
    fill_rect(px, w, h, x0, y0, 12, 5, outline)
    fill_rect(px, w, h, x0 + 1, y0 + 1, 10, 1, brass_hi)
    fill_rect(px, w, h, x0 + 1, y0 + 2, 10, 1, brass)
    fill_rect(px, w, h, x0 + 1, y0 + 3, 10, 1, brass_sh)
    # Rim groove
    fill_rect(px, w, h, x0 + 2, y0 + 1, 1, 3, outline)
    # Copper bullet tip
    fill_rect(px, w, h, x0 + 12, y0 + 1, 4, 3, copper)
    fill_rect(px, w, h, x0 + 12, y0 + 1, 3, 1, copper_hi)
    put_px(px, w, h, x0 + 16, y0 + 2, copper)
    for ox in range(12, 16):
        put_px(px, w, h, ox, y0, outline)
        put_px(px, w, h, ox, y0 + 4, outline)
    put_px(px, w, h, x0 + 16, y0 + 1, outline)
    put_px(px, w, h, x0 + 16, y0 + 3, outline)
    put_px(px, w, h, x0 + 17, y0 + 2, outline)


def draw_gear(px, w, h, cx, cy, r_out, r_in, col, hi, dark):
    for y in range(cy - r_out - 2, cy + r_out + 3):
        for x in range(cx - r_out - 2, cx + r_out + 3):
            dx, dy = x - cx, y - cy
            d2 = dx * dx + dy * dy
            ang = math.atan2(dy, dx)
            tooth = (int((ang + math.pi) / (math.pi / 4.0)) % 2) == 0
            rmax = r_out if tooth else r_out - 2
            if (r_in - 1) ** 2 <= d2 <= rmax ** 2:
                if dx + dy < -1:
                    put_px(px, w, h, x, y, hi)
                elif dx + dy > 2:
                    put_px(px, w, h, x, y, dark)
                else:
                    put_px(px, w, h, x, y, col)


def draw_sv_tank(img, ox, oy, scale=1, facing_right=True, highlight_flash=False):
    """
    Hand-crafted iconic chunky super-deformed pixel-art SV-001 style military tank.
    Logical grid: 28 x 22 pixels, drawn at integer `scale`.
    """
    # 28x22 ASCII pixel sprite template (original artwork inspired by SV-001 silhouette)
    sprite = [
        "............................",
        ".........oooooo.............",
        "........oHHHHHMo............",
        ".......oHHMMMMMDo...........",
        "......oHHMMMMMMMDooooooooo..",
        "......oHMMMSVMMMMDDDDDDDDDo.",
        ".....oHMMGGGGMMMMMDDDDDHHHo.",
        ".....oHMMGGGGMMMMDDDDDooooo.",
        "....oHHMMMMMMMMMMDo.........",
        "...ooDDMMMMMMMMDDooo........",
        "..oHHMMMMYYMMMMDDDDDo.......",
        ".oHHMMMMMYYMMMMMDDDDDo......",
        ".oHMMMMMMMMMMMMMDDDDDo......",
        ".ooDDDDDDDDDDDDDDDDDoo......",
        "..oTTTTTTTTTTTTTTTTTo.......",
        ".oTWwTWwTWwTWwTWwTWwTo......",
        ".oTWtTWtTWtTWtTWtTWtTo......",
        ".oTTTTTTTTTTTTTTTTTTTo......",
        "..oDDDDDDDDDDDDDDDDDo.......",
        "...ooooooooooooooooo........",
        "............................",
        "............................",
    ]
    pal = {
        "o": (16, 20, 14),      # crisp dark outline
        "H": (164, 184, 126),   # armor specular highlight
        "M": (106, 126, 78),    # olive armor midtone
        "D": (62, 76, 46),      # armor shadow
        "G": (92, 168, 212),    # cockpit/visor cyan tint
        "S": (196, 232, 248),   # visor glint
        "V": (212, 72, 48),     # emblem red accent
        "Y": (246, 198, 44),    # amber headlamp / stripe
        "T": (56, 62, 54),      # tread steel dark
        "W": (146, 156, 142),   # bogie wheel rim
        "w": (98, 106, 94),     # bogie wheel hub
        "t": (34, 38, 34),      # tread recess
    }
    px = img.load()
    iw, ih = img.size
    sw = len(sprite[0])
    for sy, row in enumerate(sprite):
        for sx, ch in enumerate(row):
            if ch == ".":
                continue
            rx = sx if facing_right else (sw - 1 - sx)
            col = pal[ch]
            fill_rect(px, iw, ih, ox + rx * scale, oy + sy * scale, scale, scale, col)
    if highlight_flash:
        # Crisp arcade muzzle spark right in front of barrel tip
        # In unflipped sprite, barrel ends at x=25..26, y=5..6 -> spark at x=26..27
        # When flipped (facing_right=False), barrel ends at x=1..2 -> spark at x=0..1
        fx = 26 if facing_right else 0
        fill_rect(px, iw, ih, ox + fx * scale, oy + 5 * scale, 2 * scale, 2 * scale, (255, 226, 96))
        # Tiny smoke/ember pixel above spark
        ex = (26 if facing_right else 1)
        fill_rect(px, iw, ih, ox + ex * scale, oy + 4 * scale, scale, scale, (255, 148, 48))


def draw_bezel(mode="default"):
    W, H = 400, 240
    img = Image.new("RGB", (W, H), (0, 0, 0))
    px = img.load()

    if mode == "default":
        bg_dark = (22, 27, 20)
        plate_fill = (52, 62, 44)
        plate_hi = (88, 102, 74)
        plate_sh = (32, 39, 27)
        plate_bd = (14, 17, 12)
        inner_fill = (40, 48, 35)
        inner_hi = (68, 80, 56)
        inner_sh = (24, 30, 20)
        riv_hi, riv_mid, riv_dk = (168, 178, 156), (104, 114, 96), (26, 30, 22)
        haz_y, haz_ys, haz_dk = (230, 178, 32), (176, 128, 18), (22, 22, 18)
        text_col = (232, 194, 72)
        accent_col = (196, 212, 166)
        bevel_hi = (102, 116, 86)
        bevel_dk = (20, 24, 18)
    else:
        # Tactical dark gunmetal / night-ops edition
        bg_dark = (14, 17, 21)
        plate_fill = (32, 38, 46)
        plate_hi = (64, 74, 88)
        plate_sh = (20, 24, 30)
        plate_bd = (9, 11, 14)
        inner_fill = (24, 29, 36)
        inner_hi = (48, 56, 68)
        inner_sh = (15, 18, 22)
        riv_hi, riv_mid, riv_dk = (146, 160, 178), (82, 94, 108), (16, 20, 25)
        haz_y, haz_ys, haz_dk = (208, 92, 36), (144, 56, 20), (18, 20, 24)
        text_col = (238, 156, 54)
        accent_col = (132, 178, 206)
        bevel_hi = (78, 90, 108)
        bevel_dk = (12, 14, 18)

    # Fill margins cleanly (keep center [40..360, 8..232] pure #000000)
    fill_rect(px, W, H, 0, 0, W, 8, bg_dark)
    fill_rect(px, W, H, 0, 232, W, 8, bg_dark)
    fill_rect(px, W, H, 0, 8, 40, 224, bg_dark)
    fill_rect(px, W, H, 360, 8, 40, 224, bg_dark)

    # 1. Top 8px steel header bar & Bottom 8px armor footer bar
    draw_panel(px, W, H, 0, 0, 400, 8, plate_fill, plate_hi, plate_sh, plate_bd)
    draw_panel(px, W, H, 0, 232, 400, 8, plate_fill, plate_hi, plate_sh, plate_bd)

    # Hazard corner endcaps inside 8px bars
    draw_hazard_band(px, W, H, 2, 1, 36, 6, haz_y, haz_ys, haz_dk, plate_bd)
    draw_hazard_band(px, W, H, 362, 1, 36, 6, haz_y, haz_ys, haz_dk, plate_bd)
    draw_hazard_band(px, W, H, 2, 233, 36, 6, haz_y, haz_ys, haz_dk, plate_bd)
    draw_hazard_band(px, W, H, 362, 233, 36, 6, haz_y, haz_ys, haz_dk, plate_bd)

    # Top/bottom crisp 3x5 micro stencil headers (stay within 1px..6px of 8px strips)
    top_label = "METAL SLUG - SUPER VEHICLE-001" if mode == "default" else "METAL SLUG - NIGHT OPS SV-001"
    tw = text_pixel_width(top_label, scale=1, spacing=1, font=FONT_3X5)
    draw_pixel_text(img, (W - tw) // 2, 2, top_label, text_col, scale=1, spacing=1,
                    shadow=plate_bd, font=FONT_3X5)

    bot_label = "MISSION START - OLD 3DS 1:1" if mode == "default" else "TACTICAL ARMOR - OLD 3DS 1:1"
    bw = text_pixel_width(bot_label, scale=1, spacing=1, font=FONT_3X5)
    draw_pixel_text(img, (W - bw) // 2, 234, bot_label, accent_col, scale=1, spacing=1,
                    shadow=plate_bd, font=FONT_3X5)

    # Small recessed rivet accents flanking top/bottom labels
    for rx in (44, 52, 346, 354):
        put_px(px, W, H, rx, 3, riv_hi)
        put_px(px, W, H, rx + 1, 4, riv_dk)
        put_px(px, W, H, rx, 235, riv_hi)
        put_px(px, W, H, rx + 1, 236, riv_dk)

    # 2. Left & Right 40x224 vertical armor pillars
    for side_idx, sx0 in enumerate((0, 360)):
        # Main armor plate base
        draw_panel(px, W, H, sx0 + 1, 9, 38, 222, plate_fill, plate_hi, plate_sh, plate_bd)

        # Subtle brushed steel / pixel-art weathering texture
        for y in range(12, 228):
            for x in range(sx0 + 3, sx0 + 37):
                if (x + y * 3) % 19 == 0:
                    put_px(px, W, H, x, y, inner_sh)
                elif (x * 5 + y * 7) % 31 == 0:
                    put_px(px, W, H, x, y, inner_hi)

        # Top hazard strip
        draw_hazard_band(px, W, H, sx0 + 3, 12, 34, 10, haz_y, haz_ys, haz_dk, plate_bd)

        # Top recessed badge plate
        draw_panel(px, W, H, sx0 + 3, 25, 34, 44, inner_fill, inner_sh, inner_hi, plate_bd)
        draw_rivet(px, W, H, sx0 + 6, 28, riv_hi, riv_mid, riv_dk)
        draw_rivet(px, W, H, sx0 + 33, 28, riv_hi, riv_mid, riv_dk)
        draw_rivet(px, W, H, sx0 + 6, 65, riv_hi, riv_mid, riv_dk)
        draw_rivet(px, W, H, sx0 + 33, 65, riv_hi, riv_mid, riv_dk)

        # Left side: mini SV tank silhouette + "SV-01"; Right side: gears + ammo cartridges
        if side_idx == 0:
            draw_sv_tank(img, sx0 + 6, 31, scale=1, facing_right=True)
            lbl = "SV001"
            lw = text_pixel_width(lbl, scale=1, spacing=1, font=FONT_3X5)
            draw_pixel_text(img, sx0 + (40 - lw) // 2, 57, lbl, text_col, scale=1, spacing=1,
                            shadow=plate_bd, font=FONT_3X5)
        else:
            draw_gear(px, W, H, sx0 + 14, 42, 7, 3, plate_hi, riv_hi, plate_bd)
            put_px(px, W, H, sx0 + 14, 42, haz_y)
            draw_gear(px, W, H, sx0 + 27, 52, 6, 2, riv_mid, riv_hi, plate_bd)
            put_px(px, W, H, sx0 + 27, 52, haz_y)
            lbl = "ARMY"
            lw = text_pixel_width(lbl, scale=1, spacing=1, font=FONT_3X5)
            draw_pixel_text(img, sx0 + (40 - lw) // 2, 58, lbl, text_col, scale=1, spacing=1,
                            shadow=plate_bd, font=FONT_3X5)

        # Middle armored louver/ribbed plate (y=73..154)
        draw_panel(px, W, H, sx0 + 3, 73, 34, 82, plate_fill, plate_hi, plate_sh, plate_bd)
        for ry in range(78, 150, 8):
            fill_rect(px, W, H, sx0 + 6, ry, 28, 3, plate_sh)
            fill_rect(px, W, H, sx0 + 6, ry + 3, 28, 1, plate_hi)
        # Central vertical military stencil "MS-1" / "SLUG"
        center_tag = "M-01" if side_idx == 0 else "3DS"
        cw = text_pixel_width(center_tag, scale=1, spacing=1, font=FONT_5X7)
        draw_panel(px, W, H, sx0 + 5, 102, 30, 17, inner_fill, inner_sh, inner_hi, plate_bd)
        draw_pixel_text(img, sx0 + (40 - cw) // 2, 107, center_tag, accent_col, scale=1, spacing=1,
                        shadow=plate_bd, font=FONT_5X7)

        # Lower ammo / hazard module (y=159..214)
        draw_panel(px, W, H, sx0 + 3, 159, 34, 54, inner_fill, inner_sh, inner_hi, plate_bd)
        if side_idx == 0:
            # 3 stacked .50 cal cartridges (left panel)
            for idx, cy in enumerate((165, 174, 183)):
                draw_ammo_cartridge(px, W, H, sx0 + 11, cy,
                                    (250, 224, 118), (208, 166, 48), (138, 102, 24),
                                    (236, 146, 88), (184, 96, 44), plate_bd)
            tag_b = "AMMO"
        else:
            # Vertical ammunition belt links + status LEDs (right panel)
            for idx, cy in enumerate((165, 174, 183)):
                draw_ammo_cartridge(px, W, H, sx0 + 11, cy,
                                    (250, 224, 118), (208, 166, 48), (138, 102, 24),
                                    (236, 146, 88), (184, 96, 44), plate_bd)
            tag_b = "HMG!"
        tbw = text_pixel_width(tag_b, scale=1, spacing=1, font=FONT_3X5)
        draw_pixel_text(img, sx0 + (40 - tbw) // 2, 198, tag_b, text_col, scale=1, spacing=1,
                        shadow=plate_bd, font=FONT_3X5)

        # Bottom hazard strip & corner rivets
        draw_hazard_band(px, W, H, sx0 + 3, 217, 34, 10, haz_y, haz_ys, haz_dk, plate_bd)
        draw_rivet(px, W, H, sx0 + 6, 77, riv_hi, riv_mid, riv_dk)
        draw_rivet(px, W, H, sx0 + 33, 77, riv_hi, riv_mid, riv_dk)
        draw_rivet(px, W, H, sx0 + 6, 150, riv_hi, riv_mid, riv_dk)
        draw_rivet(px, W, H, sx0 + 33, 150, riv_hi, riv_mid, riv_dk)

    # 3. Crisp 2px recessed CRT frame bordering the 320x224 center window (zero bleed!)
    # Outer bezel inner lips at x=38..39, x=360..361, y=6..7, y=232..233
    for x in range(38, 362):
        put_px(px, W, H, x, 6, bevel_hi)
        put_px(px, W, H, x, 7, bevel_dk)
        put_px(px, W, H, x, 232, bevel_dk)
        put_px(px, W, H, x, 233, bevel_hi)
    for y in range(6, 234):
        put_px(px, W, H, 38, y, bevel_hi)
        put_px(px, W, H, 39, y, bevel_dk)
        put_px(px, W, H, 360, y, bevel_dk)
        put_px(px, W, H, 361, y, bevel_hi)

    # Ensure strictly solid black in active 320x224 game window
    fill_rect(px, W, H, 40, 8, 320, 224, (0, 0, 0))
    return img


def generate_icon_variations():
    """
    Generate 4 distinct 48x48 pixel-art icon variations + 48x48 + 24x24 preview sheet.
    All are crisp at 48x48 AND readable when box-downsampled to 24x24 for 3DS HOME small icon.
    """
    icons = {}

    # Shared fiery metallic gradient for chunky letters
    fire_grad = [
        (255, 248, 176),
        (255, 222, 74),
        (250, 178, 34),
        (238, 128, 22),
        (216, 76, 18),
        (178, 38, 16),
        (132, 22, 16),
    ]

    # --- Variation 1: Sunburst Battle Sky + SV-001 Tank + Bold "MS" Steel Ribbon ---
    im1 = Image.new("RGB", (48, 48), (18, 22, 16))
    px = im1.load()
    draw_panel(px, 48, 48, 0, 0, 48, 48, (0, 0, 0), (118, 134, 102), (34, 40, 30), (12, 14, 10))
    for y in range(2, 46):
        for x in range(2, 46):
            if y < 27:
                t = y / 27.0
                px[x, y] = (int(232 - 34 * t), int(84 + 92 * t), 22)
            else:
                px[x, y] = (46, 56, 40) if ((x + y) % 6) else (34, 42, 28)
    # Dark steel header band so "MS" pops sharply even at 24x24
    fill_rect(px, 48, 48, 2, 2, 44, 11, (22, 26, 20))
    fill_rect(px, 48, 48, 2, 13, 44, 1, (248, 198, 46))
    # Bold double-wide "MS" header (ultra-clear at 24x24)
    draw_pixel_text(im1, 16, 4, "MS", (255, 232, 92), scale=1, spacing=3,
                    shadow=(8, 10, 8), gradient=fire_grad)
    draw_pixel_text(im1, 17, 4, "MS", (255, 232, 92), scale=1, spacing=3,
                    gradient=fire_grad)
    draw_sv_tank(im1, 9, 15, scale=1, facing_right=True, highlight_flash=True)
    draw_hazard_band(px, 48, 48, 2, 40, 44, 6, (244, 194, 34), (186, 132, 18), (20, 20, 18), (12, 14, 10))
    for cx, cy in ((3, 3), (44, 3)):
        draw_rivet(px, 48, 48, cx, cy, (206, 214, 198), (126, 134, 118), (28, 32, 24))
    icons["icon_v1_tank_badge.png"] = im1

    # --- Variation 2: High-Contrast "MS" 2x Gold Steel Emblem ---
    im2 = Image.new("RGB", (48, 48), (22, 28, 20))
    px = im2.load()
    draw_panel(px, 48, 48, 0, 0, 48, 48, (46, 56, 40), (112, 128, 94), (28, 34, 24), (12, 14, 10))
    draw_hazard_band(px, 48, 48, 2, 2, 44, 6, (244, 194, 34), (182, 130, 18), (22, 22, 18), (12, 14, 10))
    draw_hazard_band(px, 48, 48, 2, 40, 44, 6, (244, 194, 34), (182, 130, 18), (22, 22, 18), (12, 14, 10))
    bright_fire = [
        (255, 252, 204), (255, 234, 110), (255, 206, 52),
        (248, 168, 34), (238, 120, 26), (220, 74, 22), (192, 46, 20),
    ]
    draw_pixel_text(im2, 11, 10, "MS", (255, 228, 86), scale=2, spacing=2,
                    outline=(14, 16, 12), gradient=bright_fire)
    draw_pixel_text(im2, 7, 29, "METAL", (248, 248, 238), scale=1, spacing=1,
                    outline=(14, 16, 12), font=FONT_5X7)
    icons["icon_v2_logo_ms.png"] = im2

    # --- Variation 3: Hero SV Tank + Battle Sky + Gold "SV-001" ---
    im3 = Image.new("RGB", (48, 48), (16, 18, 16))
    px = im3.load()
    draw_panel(px, 48, 48, 0, 0, 48, 48, (0, 0, 0), (144, 158, 126), (34, 40, 30), (10, 12, 10))
    for y in range(2, 46):
        for x in range(2, 46):
            diag = (x * 0.5 + y) / 70.0
            if y < 33:
                px[x, y] = (int(232 - 70 * diag), int(76 + 116 * max(0.0, 1.0 - diag)), 22)
            else:
                px[x, y] = (42, 48, 38)
    fill_rect(px, 48, 48, 2, 2, 44, 10, (24, 28, 22))
    fill_rect(px, 48, 48, 2, 12, 44, 1, (244, 190, 42))
    draw_pixel_text(im3, 9, 4, "MS-3DS", (255, 230, 104), scale=1, spacing=1,
                    shadow=(10, 12, 10), font=FONT_5X7)
    draw_sv_tank(im3, 10, 15, scale=1, facing_right=True, highlight_flash=True)
    draw_pixel_text(im3, 6, 37, "SV-001", (250, 214, 88), scale=1, spacing=1,
                    outline=(12, 14, 10), font=FONT_5X7)
    icons["icon_v3_tank_hero.png"] = im3

    # --- Variation 4: Armored Olive/Gold Neo-Arcade Shield + Tank + Bright Gold "MS" ---
    im4 = Image.new("RGB", (48, 48), (18, 22, 18))
    px = im4.load()
    draw_panel(px, 48, 48, 0, 0, 48, 48, (48, 58, 42), (124, 138, 106), (26, 32, 22), (10, 12, 10))
    draw_panel(px, 48, 48, 4, 4, 40, 40, (176, 36, 26), (248, 204, 64), (104, 22, 16), (14, 14, 12))
    draw_rivet(px, 48, 48, 2, 2, (214, 222, 206), (124, 132, 118), (22, 26, 20))
    draw_rivet(px, 48, 48, 45, 2, (214, 222, 206), (124, 132, 118), (22, 26, 20))
    draw_rivet(px, 48, 48, 2, 45, (214, 222, 206), (124, 132, 118), (22, 26, 20))
    draw_rivet(px, 48, 48, 45, 45, (214, 222, 206), (124, 132, 118), (22, 26, 20))
    draw_sv_tank(im4, 10, 10, scale=1, facing_right=True, highlight_flash=True)
    # Chunky 2px gold "MS" emblem aligned on 2x2 grid -> stays sharp even at 24x24!
    fill_rect(px, 48, 48, 6, 32, 36, 10, (24, 28, 20))
    draw_pixel_text(im4, 15, 34, "MS", (255, 232, 86), scale=1, spacing=5, outline=(14, 14, 12))
    draw_pixel_text(im4, 16, 34, "MS", (255, 232, 86), scale=1, spacing=5)
    icons["icon_v4_arcade_shield.png"] = im4

    # Save each variation + build clear preview sheet (48x48 @ 4x + simulated 24x24 @ 4x)
    sheet = Image.new("RGB", (4 * 220 + 20, 320), (24, 26, 28))
    for idx, (fname, im) in enumerate(icons.items()):
        im.save(os.path.join(VAR_DIR, fname))
        xoff = 20 + idx * 220
        sheet.paste(im.resize((192, 192), Image.NEAREST), (xoff, 20))
        small24 = im.resize((24, 24), Image.BOX)
        sheet.paste(small24.resize((96, 96), Image.NEAREST), (xoff + 48, 220))
    sheet.save(os.path.join(VAR_DIR, "icons_preview_sheet.png"))
    return icons


def generate_banner_variations():
    """
    Generate 2 original 256x128 arcade HOME banner PNGs + preview sheet.
    bannertool makebanner converts 256x128 PNG RGBA -> LZ11 RGBA4444 CGFX.
    """
    banners = {}
    fire_grad = [
        (255, 250, 186),
        (255, 226, 86),
        (252, 178, 38),
        (240, 124, 24),
        (214, 68, 20),
        (170, 32, 18),
        (124, 18, 16),
    ]
    steel_grad = [
        (244, 248, 252),
        (212, 222, 232),
        (176, 190, 204),
        (142, 158, 172),
        (114, 128, 142),
        (88, 102, 114),
        (68, 80, 92),
    ]

    # --- Banner V1: Armored Olive + Explosive Horizon + Hero 2x SV-001 Tank ---
    b1 = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
    px = b1.load()
    # Rounded metallic arcade plaque (10px transparent margin gives nice depth in HOME Menu!)
    fill_rect(px, 256, 128, 4, 4, 248, 120, (14, 16, 12, 255))
    # Sunset war-sky gradient inside plate
    for y in range(8, 120):
        for x in range(8, 248):
            if y < 86:
                t = (y - 8) / 78.0
                r = int(172 + 64 * t)
                g = int(42 + 96 * t)
                b = int(24 + 14 * t)
            else:
                # Ground / armored deck
                r, g, b = (34, 40, 30) if ((x // 4 + y // 2) % 3) else (44, 52, 38)
            px[x, y] = (r, g, b, 255)

    # Silhouette skyline / battle ruins in background (y=62..86)
    ruins = [(12, 68, 28), (44, 74, 22), (72, 64, 18), (186, 70, 30), (220, 62, 24)]
    for rx, ry, rw in ruins:
        fill_rect(px, 256, 128, rx, ry, rw, 86 - ry, (58, 40, 32, 255))

    # Top/Bottom metallic riveted armor bars + hazard stripes
    draw_panel(px, 256, 128, 4, 4, 248, 12, (52, 62, 44, 255), (104, 118, 86, 255),
               (28, 34, 24, 255), (12, 14, 10, 255))
    draw_panel(px, 256, 128, 4, 112, 248, 12, (52, 62, 44, 255), (104, 118, 86, 255),
               (28, 34, 24, 255), (12, 14, 10, 255))
    draw_hazard_band(px, 256, 128, 8, 6, 44, 8, (240, 188, 34, 255), (178, 130, 20, 255),
                     (22, 22, 18, 255), (12, 14, 10, 255))
    draw_hazard_band(px, 256, 128, 204, 6, 44, 8, (240, 188, 34, 255), (178, 130, 20, 255),
                     (22, 22, 18, 255), (12, 14, 10, 255))
    draw_hazard_band(px, 256, 128, 8, 114, 44, 8, (240, 188, 34, 255), (178, 130, 20, 255),
                     (22, 22, 18, 255), (12, 14, 10, 255))
    draw_hazard_band(px, 256, 128, 204, 114, 44, 8, (240, 188, 34, 255), (178, 130, 20, 255),
                     (22, 22, 18, 255), (12, 14, 10, 255))

    # Left/right armored frame columns
    for sx in (4, 244):
        draw_panel(px, 256, 128, sx, 16, 8, 96, (52, 62, 44, 255), (104, 118, 86, 255),
                   (28, 34, 24, 255), (12, 14, 10, 255))

    # Micro header & footer stencil labels
    hdr = "SUPER VEHICLE-001"
    hw = text_pixel_width(hdr, scale=1, spacing=1, font=FONT_3X5)
    draw_pixel_text(b1, (256 - hw) // 2, 8, hdr, (246, 214, 96, 255), scale=1, spacing=1,
                    shadow=(12, 14, 10, 255), font=FONT_3X5)

    ftr = "NATIVE OLD 3DS PORT"
    fw = text_pixel_width(ftr, scale=1, spacing=1, font=FONT_3X5)
    draw_pixel_text(b1, (256 - fw) // 2, 116, ftr, (216, 228, 198, 255), scale=1, spacing=1,
                    shadow=(12, 14, 10, 255), font=FONT_3X5)

    # Big Hero Arcade Logo: METAL (gold/fire 3x bold) + SLUG (steel/gold 3x bold)
    for dx in (0, 1):
        draw_pixel_text(b1, 22 + dx, 28, "METAL", (255, 220, 72, 255), scale=3, spacing=4,
                        outline=(16, 14, 12, 255) if dx == 0 else None,
                        gradient=[c + (255,) for c in fire_grad])
        draw_pixel_text(b1, 34 + dx, 56, "SLUG", (220, 232, 240, 255), scale=3, spacing=4,
                        outline=(16, 18, 20, 255) if dx == 0 else None,
                        gradient=[c + (255,) for c in steel_grad])

    # Hero SV-001 Tank (scale 2 -> 56x44 px) on right side blasting forward!
    fill_rect(px, 256, 128, 170, 95, 38, 3, (18, 22, 16, 255))
    draw_sv_tank(b1, 164, 54, scale=2, facing_right=False, highlight_flash=True)
    # Corner rivets on banner frame
    for rx, ry in ((7, 9), (247, 9), (7, 117), (247, 117)):
        draw_rivet(px, 256, 128, rx, ry, (206, 214, 196, 255), (120, 130, 112, 255), (20, 24, 18, 255))

    # Tag pill at bottom-left
    draw_panel(px, 256, 128, 22, 88, 116, 16, (28, 34, 24, 255), (86, 98, 72, 255),
               (16, 20, 14, 255), (10, 12, 10, 255))
    draw_pixel_text(b1, 31, 93, "MISSION 1 READY", (250, 212, 72, 255), scale=1, spacing=1,
                    shadow=(10, 12, 10, 255), font=FONT_5X7)

    banners["banner_v1_mission.png"] = b1

    # --- Banner V2: Dark Tactical Gunmetal Plaque + Twin Hazard + Centered Emblem ---
    b2 = Image.new("RGBA", (256, 128), (0, 0, 0, 0))
    px2 = b2.load()
    draw_panel(px2, 256, 128, 4, 4, 248, 120, (24, 28, 34, 255), (86, 98, 114, 255),
               (14, 16, 20, 255), (8, 10, 12, 255))
    for y in range(16, 112):
        for x in range(12, 244):
            if (x + y) % 16 == 0:
                px2[x, y] = (32, 38, 46, 255)
            elif (x - y) % 24 == 0:
                px2[x, y] = (18, 22, 26, 255)
    draw_hazard_band(px2, 256, 128, 10, 8, 236, 7, (238, 178, 32, 255), (170, 120, 16, 255),
                     (20, 22, 24, 255), (10, 12, 14, 255))
    draw_hazard_band(px2, 256, 128, 10, 113, 236, 7, (238, 178, 32, 255), (170, 120, 16, 255),
                     (20, 22, 24, 255), (10, 12, 14, 255))
    draw_sv_tank(b2, 18, 42, scale=2, facing_right=True, highlight_flash=True)
    draw_pixel_text(b2, 92, 28, "METAL", (255, 220, 72, 255), scale=3, spacing=3,
                    outline=(12, 12, 14, 255), gradient=[c + (255,) for c in fire_grad])
    draw_pixel_text(b2, 104, 56, "SLUG", (220, 232, 240, 255), scale=3, spacing=3,
                    outline=(12, 14, 16, 255), gradient=[c + (255,) for c in steel_grad])
    draw_pixel_text(b2, 96, 92, "OLD 3DS EDITION", (184, 206, 220, 255), scale=1, spacing=1,
                    shadow=(10, 12, 14, 255), font=FONT_5X7)
    banners["banner_v2_tactical.png"] = b2

    for name, im in banners.items():
        im.save(os.path.join(VAR_DIR, name))

    sheet = Image.new("RGBA", (256 * 2 + 30, 148), (18, 20, 22, 255))
    sheet.paste(banners["banner_v1_mission.png"], (10, 10), banners["banner_v1_mission.png"])
    sheet.paste(banners["banner_v2_tactical.png"], (276, 10), banners["banner_v2_tactical.png"])
    sheet.save(os.path.join(VAR_DIR, "banners_preview_sheet.png"))
    return banners


def generate_banner_wavs(out_dir=OUT_DIR, opt_dir=OPT_AUD_DIR):
    """
    1. banner_silent.wav: 0.25s, 22050 Hz, 16-bit mono PCM all-zero -> minimal (~11 KB) HOME-safe banner audio.
    2. banner_chime.wav: 1.05s, 22050 Hz, 16-bit mono PCM synthesized original arcade fanfare chord -> optional.
    """
    os.makedirs(out_dir, exist_ok=True)
    os.makedirs(opt_dir, exist_ok=True)
    rate = 22050

    silent_path = os.path.join(out_dir, "banner_silent.wav")
    n_silent = int(rate * 0.25)
    with wave.open(silent_path, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(b"\x00\x00" * n_silent)

    chime_path = os.path.join(opt_dir, "banner_chime.wav")
    dur = 1.05
    n_chime = int(rate * dur)
    # Crisp Neo-arcade brassy 3-note arpeggio (D4 -> F#4 -> A4 -> D5 triad fadeout)
    notes = [
        (0.00, 0.13, 293.66),
        (0.11, 0.13, 369.99),
        (0.22, 0.16, 440.00),
        (0.36, 0.69, 587.33),
    ]
    samples = []
    for i in range(n_chime):
        t = i / rate
        val = 0.0
        for st, ln, freq in notes:
            if st <= t < st + ln:
                lt = t - st
                env = min(1.0, lt / 0.012) * math.exp(-lt / (ln * 0.48))
                # Soft-clipped square+sine blend for clean arcade feel without harsh aliasing
                s1 = math.sin(2.0 * math.pi * freq * lt)
                s2 = 0.35 * math.sin(2.0 * math.pi * freq * 2.0 * lt)
                s3 = 0.15 * math.sin(2.0 * math.pi * freq * 3.0 * lt)
                val += env * (s1 + s2 + s3) * 0.38
        # Final 40ms smooth tail fade to zero (prevent click/pop)
        if t > dur - 0.04:
            val *= max(0.0, (dur - t) / 0.04)
        s16 = max(-32767, min(32767, int(val * 16000)))
        samples.append(struct.pack("<h", s16))
    with wave.open(chime_path, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(b"".join(samples))


def write_t3s_assets(bezel_def, bezel_alt):
    """
    Create 512x128 packed strip sheets + .t3s atlas files (and unrotated 512x256 option)
    Wait: packing Top(400x8), Bottom(400x8), Left(40x224), Right(40x224) into 512x256
    as 4 unrotated subtextures avoids any rotation math while keeping 5.20 MiB VRAM free.
    Keep center [40..360, 8..232] and padding solid black so LZ11 crushes the file size!
    """
    for name, bezel in (("bezel_default", bezel_def), ("bezel_alt", bezel_alt)):
        # Save clean 400x240 bezel PNG
        bezel.save(os.path.join(OUT_DIR, f"{name}.png"))
        # Slice 4 exact border PNGs for tex3ds atlas (-a) or 512x256 unrotated sheet
        top = bezel.crop((0, 0, 400, 8))
        bot = bezel.crop((0, 232, 400, 240))
        left = bezel.crop((0, 8, 40, 232))
        right = bezel.crop((360, 8, 400, 232))

        sub_dir = os.path.join(T3S_DIR, name)
        os.makedirs(sub_dir, exist_ok=True)
        top.save(os.path.join(sub_dir, "top.png"))
        bot.save(os.path.join(sub_dir, "bottom.png"))
        left.save(os.path.join(sub_dir, "left.png"))
        right.save(os.path.join(sub_dir, "right.png"))

        t3s_path = os.path.join(T3S_DIR, f"{name}.t3s")
        with open(t3s_path, "w") as f:
            f.write("--atlas -f rgb565 -z auto\n")
            f.write(f"{name}/top.png\n")
            f.write(f"{name}/bottom.png\n")
            f.write(f"{name}/left.png\n")
            f.write(f"{name}/right.png\n")


def main():
    import sys
    if len(sys.argv) >= 3 and sys.argv[1] == "--wav-only":
        wav_dir = sys.argv[2]
        generate_banner_wavs(wav_dir, wav_dir)
        return
    bezel_def = draw_bezel("default")
    bezel_alt = draw_bezel("alt")
    icons = generate_icon_variations()
    banners = generate_banner_variations()
    generate_banner_wavs()
    write_t3s_assets(bezel_def, bezel_alt)

    # Set initial chosen defaults: icon_v4_arcade_shield (sharp SV tank + MS shield) and banner_v1_mission
    icons["icon_v4_arcade_shield.png"].save(os.path.join(OUT_DIR, "icon.png"))
    banners["banner_v1_mission.png"].save(os.path.join(OUT_DIR, "banner.png"))
    print("Generated all V9.2 assets in", OUT_DIR)


if __name__ == "__main__":
    main()
