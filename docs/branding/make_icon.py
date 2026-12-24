"""The port's icon: norrath_helm.png (a horned helm, local SDXL, background cut with rembg) on a midnight-indigo plate
with a gold rim. Writes norrath_icon_1024.png, norrath_icon_256.png, norrath.ico (Windows: launcher and game) and
norrath_icon_128.rgba (raw RGBA, 128 x 128: the Linux windows' icon, embedded by the launcher and the game).
Needs Pillow only: python3 docs/branding/make_icon.py
With a font, the README's norrath_banner.png instead: make_icon.py build/launcher/fonts/Cinzel[wght].ttf"""
import os
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont

OUT = os.path.dirname(os.path.abspath(__file__))
S = 1024


def icon():
    mask = Image.new('L', (S, S))
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.2), fill=255)
    # Radial plate: lit indigo in the middle, near black at the corners.
    plate = Image.composite(Image.new('RGB', (S, S), (10, 10, 30)), Image.new('RGB', (S, S), (44, 38, 104)),
                            Image.radial_gradient('L').resize((S, S))).convert('RGBA')
    out = Image.new('RGBA', (S, S))
    out.paste(plate, (0, 0), mask)
    ImageDraw.Draw(out).rounded_rectangle([14, 14, S - 15, S - 15], radius=int(S * 0.19), outline=(202, 138, 4, 255), width=18)
    helm = Image.open(os.path.join(OUT, 'norrath_helm.png')).convert('RGBA')
    w = int(S * 0.86)
    h = int(helm.height * w / helm.width)
    if h > S * 0.82:
        h = int(S * 0.82)
        w = int(helm.width * h / helm.height)
    helm = helm.resize((w, h), Image.LANCZOS)
    x, y = (S - w) // 2, (S - h) // 2 + int(S * 0.02)
    shadow = Image.new('RGBA', (S, S))
    shadow.paste((0, 0, 0, 200), (x, y + 14), helm.split()[3])  # keeps the helm apart from the plate at 16 px
    out.alpha_composite(shadow.filter(ImageFilter.GaussianBlur(14)))
    out.alpha_composite(helm, (x, y))
    out.putalpha(Image.composite(out.split()[3], Image.new('L', (S, S)), mask))
    return out


def banner(font):
    out = Image.composite(Image.new('RGB', (2000, 600), (10, 10, 30)), Image.new('RGB', (2000, 600), (44, 38, 104)),
                          Image.radial_gradient('L').resize((2000, 600))).convert('RGBA')
    helm = Image.open(os.path.join(OUT, 'norrath_helm.png')).convert('RGBA')
    helm.thumbnail((460, 460), Image.LANCZOS)
    out.alpha_composite(helm, (330 - helm.width // 2, 300 - helm.height // 2))
    d = ImageDraw.Draw(out)
    for text, size, y, colour in (('Champions of Norrath', 112, 265, (232, 196, 110)), ('Native PC port', 54, 385, (190, 188, 214))):
        d.text((1270, y), text, font=ImageFont.truetype(font, size), fill=colour, anchor='mm')
    return out.convert('RGB')


if __name__ == '__main__' and len(sys.argv) > 1:
    banner(sys.argv[1]).save(os.path.join(OUT, 'norrath_banner.png'), optimize=True)
elif __name__ == '__main__':
    big = icon()
    big.save(os.path.join(OUT, 'norrath_icon_1024.png'), optimize=True)
    big.resize((256, 256), Image.LANCZOS).save(os.path.join(OUT, 'norrath_icon_256.png'), optimize=True)
    big.save(os.path.join(OUT, 'norrath.ico'), sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
    small = big.resize((128, 128), Image.LANCZOS).tobytes()
    assert len(small) == 128 * 128 * 4
    with open(os.path.join(OUT, 'norrath_icon_128.rgba'), 'wb') as f:
        f.write(small)
    print('icon done')
