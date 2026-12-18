"""The app's icon, drawn here: a pointed silver cross with bat wings on blood red, an original picture with nothing of
the game's in it. Run it after changing the drawing; what it writes is committed, so a build needs none of this.

    python tools/icon/make_icon.py            tools/icon/icon.svg and icon.ico (the Windows programs' icon)
    python tools/icon/make_icon.py --android  also the Android launcher icon's layers in android/app/src/main/res

Needs Pillow, and Chrome or Edge to turn the SVG into pixels. The canvas is an Android adaptive icon's: 108 across, of
which a launcher shows the middle 72; the Windows icon is that middle with rounded corners.
"""
import io
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
RES = HERE.parents[1] / "android" / "app" / "src" / "main" / "res"
BACKGROUND = ((0, "#a5122a"), (.5, "#760b1e"), (1, "#3a0510"))  # top to bottom, from y 18 to 90
LINE = "#12080d"
LIGHT, MIDDLE, DARK = "#f4efe4", "#b9b2ab", "#6f6870"
RUBY_LIGHT, RUBY, RUBY_DARK = "#ff6a5e", "#c5132a", "#6b0718"
SIZES = (256, 128, 64, 48, 40, 32, 24, 20, 16)
BROWSERS = (r"C:\Program Files\Google\Chrome\Application\chrome.exe",
            r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe", "/usr/bin/google-chrome", "/usr/bin/chromium")


def path(d, fill=None, stroke=None, width=0, cap="butt"):
    return {"d": d, "fill": fill, "stroke": stroke, "width": width, "cap": cap}


def group(children, x=0, y=0, rotate=0, scale=1):
    return {"children": children, "x": x, "y": y, "rotate": rotate, "scale": scale}


def polygon(*points):
    return "M" + "L".join(f"{x:g} {y:g}" for x, y in points) + "Z"


def xs(side, *p):
    return " ".join(f"{side * p[i]:g} {p[i + 1]:g}" for i in range(0, len(p), 2))


def wing(side, fill, bone):
    k = lambda *p: xs(side, *p)  # noqa: E731
    skin = (f"M{k(0, -4)}C{k(6, -5, 10, -9, 13, -17)}L{k(15, -21.5)}L{k(16.5, -17.5)}C{k(24, -16.5, 31, -9, 33.5, 5)}"
            f"C{k(30, 1.5, 27, 2.5, 25.2, 10)}C{k(22, 5, 18, 6.5, 16.2, 14)}C{k(13, 9, 8, 9, 0, 15)}Z")
    bones = (f"M{k(0, -3)}C{k(6, -4, 11, -8, 15, -17)}M{k(15, -17)}C{k(23, -14, 29, -7, 33, 4)}"
             f"M{k(15, -17)}C{k(20, -9, 24, 0, 25.2, 9)}M{k(15, -17)}C{k(16.5, -7, 17, 4, 16.2, 13)}")
    return [path(skin, fill), path(bones, None, bone, 1.3, "round")]


SHAFT, BARB, HEAD = 3.2, 7.6, 9  # an arm's half width, its head's half width, how far below the tip that is


def arm_edge(side, length):
    """one side of an arm that points up, from the crossing out to its tip"""
    k = lambda *p: xs(side, *p)  # noqa: E731
    t = -length
    return (f"L{k(SHAFT, -SHAFT)}L{k(SHAFT, t + HEAD + 5.6)}Q{k(SHAFT + .25, t + HEAD + 1.8, BARB, t + HEAD)}"
            f"Q{k(BARB * .32, t + HEAD * .68)} 0 {t:g}")


def arm_outline(length):
    t = -length
    back = (f"Q{xs(-1, BARB * .32, t + HEAD * .68, BARB, t + HEAD)}"
            f"Q{xs(-1, SHAFT + .25, t + HEAD + 1.8, SHAFT, t + HEAD + 5.6)}L{xs(-1, SHAFT, -SHAFT)}Z")
    return "M0 0" + arm_edge(1, length) + back


def diamond(r):
    return polygon((0, -r), (r, 0), (0, r), (-r, 0))


def stone(r, light, middle, dark):
    return [path(diamond(r), middle), path(polygon((0, -r), (0, 0), (-r, 0)), light),
            path(polygon((0, r), (0, 0), (r, 0)), dark)]


# each arm's turn, length, and the shades of its left and right facets: lit from the top left
ARMS = ((0, 21.5, LIGHT, MIDDLE), (90, 20.5, LIGHT, DARK), (180, 41.5, DARK, LIGHT), (-90, 20.5, DARK, LIGHT))


def picture():
    cross = [group([path(arm_outline(n), LINE, LINE, 2.2)], rotate=a) for a, n, _, _ in ARMS]
    cross += [group([path("M0 0" + arm_edge(-1, n) + "Z", left), path("M0 0" + arm_edge(1, n) + "Z", right)], rotate=a)
              for a, n, left, right in ARMS]
    cross += [path(diamond(6.2), LINE), *stone(5.1, LIGHT, MIDDLE, DARK),
              path(diamond(3.9), LINE), *stone(3.1, RUBY_LIGHT, RUBY, RUBY_DARK)]
    return [group(wing(-1, "#1a0c14", "#5a2634") + wing(1, "#0e060b", "#471b28"), 54, 45.5), group(cross, 54, 43.5)]


def silhouette():
    """Android's themed icon: one colour, the wings' bones left out of it, the cross parted from them by a gap"""
    k = []
    for side in (-1, 1):
        k += [wing(side, "#ffffff", None)[0]]
    cross = [group([path(arm_outline(n), "#ffffff")], rotate=a) for a, n, _, _ in ARMS]
    return group(k, 54, 45.5), group(cross, 54, 43.5)


def svg_of(items):
    out = ""
    for i in items:
        if "children" in i:
            move = f'translate({i["x"]:g} {i["y"]:g}) rotate({i["rotate"]:g}) scale({i["scale"]:g})'
            out += f'<g transform="{move}">{svg_of(i["children"])}</g>'
        else:
            out += f'<path d="{i["d"]}" fill="{i["fill"] or "none"}"'
            if i["stroke"]:
                out += (f' stroke="{i["stroke"]}" stroke-width="{i["width"]:g}" stroke-linecap="{i["cap"]}"'
                        ' stroke-miterlimit="4"')
            out += "/>"
    return out


def windows_svg():
    stops = "".join(f'<stop offset="{o:g}" stop-color="{c}"/>' for o, c in BACKGROUND)
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="18 18 72 72"><defs>'
            f'<linearGradient id="bg" x1="0" y1="18" x2="0" y2="90" gradientUnits="userSpaceOnUse">{stops}</linearGradient>'
            '<clipPath id="corners"><rect x="18" y="18" width="72" height="72" rx="14"/></clipPath></defs>'
            '<g clip-path="url(#corners)"><rect x="18" y="18" width="72" height="72" fill="url(#bg)"/>'
            f'{svg_of(picture())}</g></svg>\n')


def render(svg, size=1024):
    from PIL import Image
    browser = next((b for b in BROWSERS if Path(b).is_file()), None)
    if not browser:
        sys.exit("no Chrome or Edge to draw the SVG with")
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        page, shot = Path(tmp) / "icon.html", Path(tmp) / "icon.png"
        page.write_text('<body style="margin:0;overflow:hidden">' + svg.replace("<svg ", f'<svg width="{size}" height="{size}" ', 1),
                        encoding="utf-8")
        subprocess.run([browser, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--force-device-scale-factor=1",
                        "--default-background-color=00000000", f"--user-data-dir={tmp}/profile",
                        f"--window-size={size},{size}", f"--screenshot={shot}", page.as_uri()],
                       check=True, capture_output=True, timeout=120)
        return Image.open(io.BytesIO(shot.read_bytes())).convert("RGBA")


def ico(image):
    """256 as a PNG, the smaller ones as bitmaps, which every reader of an .ico takes"""
    from PIL import Image
    images = []
    for n in SIZES:
        small = image.resize((n, n), Image.LANCZOS)
        if n == 256:
            data = io.BytesIO()
            small.save(data, "PNG", optimize=True)
            images.append(data.getvalue())
        else:
            pixels = small.transpose(Image.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
            images.append(struct.pack("<IiiHHIIiiII", 40, n, n * 2, 1, 32, 0, 0, 0, 0, 0, 0) + pixels +
                          bytes((n + 31) // 32 * 4 * n))
    at = 6 + 16 * len(SIZES)
    head = struct.pack("<HHH", 0, 1, len(SIZES))
    for n, data in zip(SIZES, images):
        head += struct.pack("<BBBBHHII", n & 255, n & 255, 0, 0, 1, 32, len(data), at)
        at += len(data)
    return head + b"".join(images)


def vector(items, indent="    "):
    out = ""
    for i in items:
        if "children" in i:
            out += (f'{indent}<group android:translateX="{i["x"]:g}" android:translateY="{i["y"]:g}"'
                    f' android:rotation="{i["rotate"]:g}" android:scaleX="{i["scale"]:g}" android:scaleY="{i["scale"]:g}">\n'
                    f'{vector(i["children"], indent + "    ")}{indent}</group>\n')
        else:
            out += f'{indent}<path android:pathData="{i["d"]}"'
            if i["fill"]:
                out += f' android:fillColor="{i["fill"]}"'
            if i["stroke"]:
                out += (f' android:strokeColor="{i["stroke"]}" android:strokeWidth="{i["width"]:g}"'
                        f' android:strokeLineCap="{i["cap"]}" android:strokeMiterLimit="4"')
            out += " />\n"
    return out


def drawable(body, extra=""):
    return ('<?xml version="1.0" encoding="utf-8"?>\n<!-- written by tools/icon/make_icon.py -->\n'
            f'<vector xmlns:android="http://schemas.android.com/apk/res/android"{extra}\n'
            '    android:width="108dp" android:height="108dp" android:viewportWidth="108" android:viewportHeight="108">\n'
            f'{body}</vector>\n')


def android():
    # a little smaller than on Windows: all of it inside the middle 66, which no launcher's shape cuts into
    s = .94
    inset = lambda items: [group(items, 54 * (1 - s), 54 * (1 - s), scale=s)]  # noqa: E731
    stops = "".join(f'                <item android:offset="{o:g}" android:color="{c}" />\n' for o, c in BACKGROUND)
    background = ('    <path android:pathData="M0 0H108V108H0Z">\n        <aapt:attr name="android:fillColor">\n'
                  '            <gradient android:type="linear" android:startX="0" android:startY="18"'
                  ' android:endX="0" android:endY="90">\n'
                  f'{stops}            </gradient>\n        </aapt:attr>\n    </path>\n')
    files = {
        "drawable/ic_launcher_background.xml": drawable(background, ' xmlns:aapt="http://schemas.android.com/aapt"'),
        "drawable/ic_launcher_foreground.xml": drawable(vector(inset(picture()))),
        "drawable/ic_launcher_monochrome.xml": drawable(vector(inset(list(silhouette())))),
        "mipmap-anydpi/ic_launcher.xml": (
            '<?xml version="1.0" encoding="utf-8"?>\n<!-- written by tools/icon/make_icon.py -->\n'
            '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
            '    <background android:drawable="@drawable/ic_launcher_background" />\n'
            '    <foreground android:drawable="@drawable/ic_launcher_foreground" />\n'
            '    <monochrome android:drawable="@drawable/ic_launcher_monochrome" />\n</adaptive-icon>\n')}
    for name, text in files.items():
        (RES / name).parent.mkdir(parents=True, exist_ok=True)
        (RES / name).write_text(text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    svg = windows_svg()
    (HERE / "icon.svg").write_text(svg, encoding="utf-8", newline="\n")
    (HERE / "icon.ico").write_bytes(ico(render(svg)))
    if "--android" in sys.argv[1:]:
        android()
