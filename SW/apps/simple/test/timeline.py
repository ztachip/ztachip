# SPDX-License-Identifier: Apache-2.0
"""Draw the current vector-add run in GDB using only the Python standard library."""


def vector_timeline(path, rows, span, settings, rate):
    """Rows contain relative PCORE, AXI read and AXI write cycles by HART."""
    ink, muted = "#102d43", "#496277"
    colors = ("#00798b", "#c34c1f")
    read = rows[0][1] | rows[1][1]
    write = rows[0][2] | rows[1][2]
    active = read | write
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1280 474" '
           'width="1280" height="474" font-family="DejaVu Sans, sans-serif">',
           '<title>Two HARTs sharing AXI during INT16 vector addition</title>']

    def label(x, y, text, size=17, color=ink, weight=400, align="start"):
        svg.append(f'<text x="{x}" y="{y}" font-size="{size}" fill="{color}" '
                   f'font-weight="{weight}" text-anchor="{align}">{text}</text>')

    def rect(x, y, w, h, fill):
        svg.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="{fill}"/>')

    rect(0, 0, 1280, 474, "#ffffff")
    label(36, 46, "Two HARTs sharing the AXI bus", 30, weight=700)
    label(36, 80, f'INT16 vector add   /   {settings["ddr_mt"]:g} MT/s ×{settings["ddr_width"]}'
          f' memory model   /   128-bit AXI at {settings["soc_mhz"]} MHz', 18, muted)
    for hart in range(2):
        x = 975 + 142 * hart
        rect(x, 29, 20, 20, colors[hart])
        label(x + 29, 46, f"HART {hart}", 18, weight=700)
    label(1244, 80, f"{len(active):,} of {span:,} cycles active", 18, ink, 700, "end")

    # Group consecutive beats into paths. A single cycle is visible on zoom.
    scale = 1075 / span
    step = next(n * 10**p for p in range(6) for n in (1, 2, 5) if n * 10**p >= span / 9)
    for tick in range(0, span, step):
        x = round(163 + tick * scale, 2)
        rect(x, 109, 1, 200, "#cad7e1")
        label(x, 334, f"{tick:,}", 15, muted, align="middle")
    label(36, 334, "AXI cycles", 15, muted)
    for i, name in enumerate(("PCORE", "AXI read", "AXI write")):
        y = 122 + 66 * i
        rect(163, y, 1075, 43, "#e7eef3")
        label(36, y + 28, name, 19, weight=700)
        for hart, color in enumerate(colors):
            ticks = sorted(rows[hart][i])
            if not ticks:
                continue
            start = last = ticks[0]
            runs = []
            for t in ticks[1:] + [span + 1]:
                if t != last + 1:
                    x = 163 + scale * start
                    w = scale * (last - start + 1)
                    runs.append(f"M{x:.3f} {y}h{w:.3f}v43h-{w:.3f}Z")
                    start = t
                last = t
            svg.append(f'<path fill="{color}" d="{"".join(runs)}"/>')
    rect(1238, 109, 2, 200, muted)
    rect(36, 361, 1208, 83, "#eff5f8")
    stats = [("Active", active), ("Read", read), ("Write", write), ("Simultaneous", read & write)]
    for i, (name, cycles) in enumerate(stats):
        label(60 + i * 228, 390, name, 16, muted)
        label(60 + i * 228, 426, f"{len(cycles)/span:.1%}", 26, weight=700)
    label(978, 390, "Vector payload", 16, muted)
    label(978, 426, f"{rate:.2f} GB/s", 26, weight=700)
    svg.append("</svg>")
    path.write_text("\n".join(svg) + "\n", encoding="utf-8")
