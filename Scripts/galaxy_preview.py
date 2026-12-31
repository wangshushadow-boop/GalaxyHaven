"""将游戏生成器的 JSON 星表绘制为可直接查看的 SVG，不参与星球生成。"""
import math
import random
from xml.sax.saxutils import escape


def render(atlas):
    nodes = {p["id"]: p for p in atlas["nodes"]}
    center = 450
    coords = {key: (center + p["x"] * 410, center - p["y"] * 410) for key, p in nodes.items()}
    colors = {"青森": "#65e4c9", "赤岩": "#ff947c", "霜海": "#78bfff", "金砂": "#ffd489"}
    homes = [p for p in nodes.values() if p["type"] == "私人星球"]
    border = next(p for p in nodes.values() if p["type"] == "边境星球")
    border_color = "#f268a6"
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" width="1240" height="900" viewBox="0 0 1240 900">',
           '<title>GalaxyHaven 跃迁星图</title>',
           '<style>text{font-family:"Segoe UI","Microsoft YaHei",sans-serif}</style>',
           '<defs><radialGradient id="sky"><stop stop-color="#1a3046"/>'
           '<stop offset="1" stop-color="#070f1e"/></radialGradient>'
           '<radialGradient id="star"><stop stop-color="#fffcef"/>'
           '<stop offset="1" stop-color="#ffbd5c"/></radialGradient></defs>',
           '<rect width="1240" height="900" fill="#070f1e"/>',
           '<rect width="900" height="900" fill="url(#sky)"/>']

    def text(x, y, value, size=16, color="#e2ecff", anchor="start"):
        svg.append(f'<text x="{x}" y="{y}" font-size="{size}" fill="{color}" '
                   f'text-anchor="{anchor}">{escape(str(value))}</text>')

    def circle(x, y, radius, fill, extra=""):
        svg.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{radius:.1f}" fill="{fill}" {extra}/>')

    # 星尘只用于预览，不写入星表。按航线插值，换布局后无需复刻螺线公式。
    rng = random.Random(atlas["seed"])
    for _ in range(1250):
        circle(rng.random()*900, rng.random()*900, rng.uniform(.2, 1.1), "#a2c9ff", 'opacity=".32"')
    for radius in (100, 200, 300, 410):
        circle(center, center, radius, "none", 'stroke="#35465c" stroke-dasharray="2 6"')
    for link in atlas["links"]:
        x, y = coords[link["from"]]
        u, v = coords[link["to"]]
        target = nodes[link["to"]]
        color = border_color if target is border else colors.get(target["arm"], "#dfadff")
        bend = 0 if link["from"] == atlas["origin"] else -.16
        a, b = (x+u)/2 + (v-y)*bend, (y+v)/2 - (u-x)*bend
        private = target["type"] == "私人星球"
        if not private:
            for _ in range(190):
                t = rng.random()
                px = (1-t)**2*x + 2*t*(1-t)*a + t*t*u
                py = (1-t)**2*y + 2*t*(1-t)*b + t*t*v
                circle(rng.gauss(px, 14), rng.gauss(py, 14), rng.uniform(.2, 1.4), color, 'opacity=".25"')
        dash = 'stroke-dasharray="5 6"' if private else ""
        svg.append(f'<path d="M{x} {y} Q{a} {b} {u} {v}" fill="none" stroke="{color}" '
                   f'stroke-width="1.5" opacity=".73" {dash}/>')

    for key, p in nodes.items():
        x, y = coords[key]
        name = p["name"]
        svg.append(f'<g><title>{escape(key + " · " + name)} · {p["diameterM"]} m</title>')
        if key == atlas["origin"]:
            circle(x, y, 28, "#ffd284", 'opacity=".15"')
            circle(x, y, 18, "url(#star)")
        else:
            color = border_color if p is border else colors.get(p["arm"], "#dfadff")
            r = 8 * math.sqrt(p["diameterM"]/500)
            circle(x, y, r+5, color, 'opacity=".2"')
            circle(x, y, r, color, 'stroke="#061322" stroke-width="2"')
            if key == atlas["starter"]:
                circle(x, y, r+6, "none", 'stroke="#ffffff"')
        label = name if p["arm"] else ("主星" if key == atlas["origin"] else key)
        svg.append(f'<rect x="{x-20}" y="{y+18}" width="40" height="21" rx="5" fill="#08111e" opacity=".88"/>')
        text(x, y+34, label, 14, anchor="middle")
        svg.append('</g>')

    svg.append('<path d="M900 44V856" stroke="#2a3a53"/>')
    text(940, 80, f'GALAXY HAVEN    /    {atlas["version"]:02}', 15, "#8faecf")
    text(940, 136, "银河跃迁图", 34)
    text(940, 174, f'种子 {atlas["seed"]}   ·   {len(nodes)} 颗星球   ·   {len(atlas["links"])} 条航线', 14)
    main = nodes[atlas["origin"]]
    text(940, 244, f'中央主星   /   {main["diameterM"]} m', 20, "#ffd489")
    text(940, 276, f'首次出航    银河中心 → {nodes[atlas["starter"]]["name"]}', 16)
    for i, (arm, color) in enumerate(colors.items()):
        planets = [p for p in nodes.values() if p["arm"] == arm]
        if planets:
            y = 354 + i*87
            circle(946, y-6, 6, color)
            text(966, y, f'{arm}臂    {planets[0]["resources"]}', 18, color)
            text(966, y+28, "  ·  ".join(p["name"] for p in planets), 13, "#b3c5dd")
    text(940, 694, f'{border["id"]}   {border["name"]}    ·    轨道争夺', 18, border_color)
    text(940, 731, f"私人家园    {len(homes)} 颗", 18, "#dfadff")
    text(940, 765, "虚线为授权航线" if homes else "仅显示公共星图", 14, "#b3c5dd")
    text(940, 836, "星图距离与球体直径使用独立比例", 14, "#8faecf")
    return "\n".join(svg + ["</svg>"])
