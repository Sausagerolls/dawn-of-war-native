# Draws this project's app icons as SVG: original art, a rising sun behind a ruined skyline, and the game's name.
# Run in this folder, then convert each SVG to PNG with sips.
import math
GAMES = {"dow": (["DAWN", "OF WAR"], "#5a1408", "#f08a24", "#ffd97a"), "winter": (["WINTER", "ASSAULT"], "#0d2a45", "#6fb4dd", "#f2fbff"),
         "crusade": (["DARK", "CRUSADE"], "#12240f", "#5c8f2c", "#d6f07a"), "soulstorm": (["SOUL", "STORM"], "#24103f", "#8a48c4", "#f0c4ff"), "launcher": (["LAUNCHER"], "#1c1c20", "#8a5a2c", "#ffc46b")}
for name, (words, dark, mid, light) in GAMES.items():
    rays = "".join(f'<polygon points="512,560 {512 + 1100 * math.cos(a - .05):.0f},{560 + 1100 * math.sin(a - .05):.0f} {512 + 1100 * math.cos(a + .05):.0f},{560 + 1100 * math.sin(a + .05):.0f}" fill="{light}" opacity=".16"/>' for a in [math.pi + k * math.pi / 12 for k in range(13)])
    towers = "M0,700 L0,520 L70,470 L70,560 L150,560 L150,380 L190,330 L230,380 L230,600 L330,600 L330,500 L390,450 L390,640 L640,640 L640,430 L690,480 L690,590 L780,590 L780,350 L820,280 L860,350 L860,560 L940,560 L940,460 L1024,520 L1024,1024 L0,1024 Z"
    size = 190 if len(words) == 1 or max(map(len, words)) < 6 else 180
    text = "".join(f'<text x="512" y="{(900 if len(words) == 1 else 800 + 165 * k)}" font-family="Futura-CondensedExtraBold, Impact, sans-serif" font-size="{size}" text-anchor="middle" fill="{light}">{w}</text>' for k, w in enumerate(words))
    open(name + ".svg", "w").write(f'<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024"><defs><linearGradient id="s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="{dark}"/><stop offset=".62" stop-color="{mid}"/></linearGradient></defs>'
        f'<rect width="1024" height="1024" fill="url(#s)"/>{rays}<circle cx="512" cy="560" r="210" fill="{light}"/><path d="{towers}" fill="#0b0a0c"/>{text}</svg>')
