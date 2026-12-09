import csv
import statistics
import sys
from pathlib import Path

import matplotlib

matplotlib.use("Agg")  # draw into files
import matplotlib.pyplot as plt

# File name -> name in the figures and tables
SCENARIOS = [
    ("honest", "Honest"),
    ("silent_backup", "Silent backup"),
    ("wrong_reply", "Wrong reply"),
    ("flood", "Flood"),
    ("equivocation", "Equivocation"),
    ("silent_primary", "Silent primary"),
    ("forged_before_fix", "Forged (before fix)"),
    ("forged_fix", "Forged (after fix)"),
    ("equivocation_stuck", "Equivocation-stuck"),
]

# Colors
MEAN_COLOR = "#257de0"
P95_COLOR = "#f47230"
INK = "#191919"
INK_2 = "#666666"
GRID = "#e7e7e7"
AXIS = "#c2c2c2"

LATENCY_KEYS = ("mean_latency_us", "p95_latency_us")


# reading the CSV files

def read_rows(path):
    if not path.exists():
        print(f"skip {path.name}: file not found")
        return None
    lines = path.read_text().splitlines()
    for i, line in enumerate(lines):  # skip anything printed before the header (trace)
        if line.startswith(("seed,", "profile,")):
            return list(csv.DictReader(lines[i:]))
    print(f"skip {path.name}: no header line (seed,... or profile,...)")
    return None


def number(value):
    try:
        return float(value)
    except (TypeError, ValueError):
        return None


def summarize(rows):
    s = {
        "runs": len(rows),
        "safe": sum(r["safety"] == "SAFE" for r in rows),
        "live": sum(r["liveness"] == "LIVE" for r in rows),
    }
    for name in LATENCY_KEYS + ("messages_per_request", "bytes_per_request", "accepted",
                                "issued", "throughput_req_per_s"):
        values = [v for v in (number(r.get(name)) for r in rows) if v is not None]
        s[name] = statistics.mean(values) if values else None
        s[name + "_min"] = min(values) if values else None
        s[name + "_max"] = max(values) if values else None
    return s


# tables

def fmt(value, digits=0):
    return "-" if value is None else f"{value:,.{digits}f}"


def attack_table(results):
    lines = ["| Scenario | SAFE | LIVE | Accepted | Mean latency (µs) | p95 latency (µs) "
             "| Messages/request | Bytes/request |",
             "|---|---|---|---|---|---|---|---|"]
    for key, label in SCENARIOS:
        s = results.get(key)
        if s is None:
            continue
        lines.append(f"| {label} | {s['safe']}/{s['runs']} | {s['live']}/{s['runs']} "
                     f"| {fmt(s['accepted'])} | {fmt(s['mean_latency_us'])} "
                     f"| {fmt(s['p95_latency_us'])} | {fmt(s['messages_per_request'], 1)} "
                     f"| {fmt(s['bytes_per_request'])} |")
    return "\n".join(lines)


def network_table(profiles, summaries):
    lines = ["| Profile | SAFE | LIVE | Accepted (mean) | Mean latency (µs) | p95 latency (µs) "
             "| Throughput (req/s) |",
             "|---|---|---|---|---|---|---|"]
    for p, s in zip(profiles, summaries):
        lines.append(f"| {p} | {s['safe']}/{s['runs']} | {s['live']}/{s['runs']} "
                     f"| {fmt(s['accepted'])}/{fmt(s['issued'])} | {fmt(s['mean_latency_us'])} "
                     f"| {fmt(s['p95_latency_us'])} | {fmt(s['throughput_req_per_s'])} |")
    return "\n".join(lines)


# drawing helpers

def style(ax, title, xlabel):
    ax.set_title(title, loc="left", color=INK, pad=20)
    ax.set_xlabel(xlabel, color=INK_2)
    ax.grid(axis="x", color=GRID, linewidth=0.8)
    ax.set_axisbelow(True)
    for side in ("top", "right", "bottom"):
        ax.spines[side].set_visible(False)
    ax.spines["left"].set_color(AXIS)
    ax.tick_params(colors=INK_2, length=0)


def legend(ax):
    ax.legend(frameon=False, labelcolor=INK_2, ncol=2, loc="lower left",
              bbox_to_anchor=(0, 1.0), borderaxespad=0.2, handlelength=1.2)


def spread(s, key, scale):
    return [(s[key] - s[key + "_min"]) / scale, (s[key + "_max"] - s[key]) / scale]


def bars(ax, names, summaries, series, scale):
    height = 0.8 / len(series)
    ends = [0.0] * len(names)
    for n, (key, color, label) in enumerate(series):
        offset = (n - (len(series) - 1) / 2) * height
        lengths = [s[key] / scale for s in summaries]
        errors = list(zip(*[spread(s, key, scale) for s in summaries]))
        ax.barh([i + offset for i in range(len(names))], lengths, height * 0.92, color=color,
                label=label, xerr=errors,
                error_kw={"ecolor": INK, "elinewidth": 0.8, "capsize": 2})
        ends = [max(e, s[key + "_max"] / scale) for e, s in zip(ends, summaries)]
    ax.set_yticks(range(len(names)))
    ax.set_yticklabels(names)
    ax.set_ylim(len(names) - 0.5, -0.5)  # first scenario at the top
    return ends


def label_changes(ax, summaries, key, ends):
    base = summaries[0][key]
    for i, (s, end) in enumerate(zip(summaries, ends)):
        text = "baseline" if i == 0 else f"{(s[key] / base - 1) * 100:+.0f}%"
        ax.annotate(text, (end, i), xytext=(4, 0), textcoords="offset points",
                    ha="left", va="center", color=INK, fontsize=8)
    ax.set_xlim(0, max(ends) * 1.25)  # room for the labels


def save(fig, out, name):
    fig.savefig(out / f"{name}.pdf")
    fig.savefig(out / f"{name}.png", dpi=200)
    plt.close(fig)
    print(f"wrote {out / name}.pdf and .png")


# the two figures

def attack_figure(results, out):
    chosen = []
    for key, label in SCENARIOS:
        s = results.get(key)
        if s is None:
            continue
        if s["safe"] == s["runs"] and s["live"] == s["runs"]:
            chosen.append((label, s))
        else:
            print(f"Figure 1: '{label}' left out (not SAFE and LIVE in every run)")
    if not chosen or chosen[0][0] != "Honest":
        print("Figure 1 skipped: it needs honest.csv as the baseline")
        return

    names = [label for label, _ in chosen]
    summaries = [s for _, s in chosen]
    fig, (left, right) = plt.subplots(1, 2, figsize=(7.2, 0.45 * len(names) + 1.3),
                                      sharey=True, constrained_layout=True)

    ends = bars(left, names, summaries, [("mean_latency_us", MEAN_COLOR, "Mean"),
                                         ("p95_latency_us", P95_COLOR, "p95")], 1000)
    label_changes(left, summaries, "mean_latency_us", ends)
    style(left, "(a) Latency of a request", "Latency (ms)")
    legend(left)

    ends = bars(right, names, summaries, [("messages_per_request", MEAN_COLOR, None)], 1)
    label_changes(right, summaries, "messages_per_request", ends)
    style(right, "(b) Messages sent per request", "Messages")

    save(fig, out, "attack_cost")


def network_figure(rows, out):
    profiles = list(dict.fromkeys(r["profile"] for r in rows))  # keep the order of the file
    groups = [[r for r in rows if r["profile"] == p] for p in profiles]
    summaries = [summarize(g) for g in groups]

    fig, (left, right) = plt.subplots(1, 2, figsize=(7.2, 0.45 * len(profiles) + 1.3),
                                      sharey=True, constrained_layout=True)

    # (a) one dot per run: how many requests were accepted, and how many runs were LIVE
    issued = max(s["issued_max"] for s in summaries)
    for i, (group, s) in enumerate(zip(groups, summaries)):
        accepted = [number(r["accepted"]) for r in group]  # in seed order
        offsets = [(k - (len(accepted) - 1) / 2) * 0.06 for k in range(len(accepted))]
        left.scatter(accepted, [i + o for o in offsets], s=16, color=MEAN_COLOR,
                     edgecolors="white", linewidths=0.6, zorder=3)
        left.annotate(f"{s['live']}/{s['runs']} LIVE", (issued, i), xytext=(8, 0),
                      textcoords="offset points", ha="left", va="center", color=INK, fontsize=8)
    left.set_yticks(range(len(profiles)))
    left.set_yticklabels(profiles)
    left.set_ylim(len(profiles) - 0.5, -0.5)  # first profile at the top
    left.set_xlim(0, issued * 1.35)
    left.set_xticks([issued * k / 4 for k in range(5)])  # 0, 75, 150, 225, 300
    style(left, "(a) Accepted requests, one dot per run", f"Accepted requests (of {issued:.0f})")

    # (b) latency of the accepted requests
    ends = bars(right, profiles, summaries, [("mean_latency_us", MEAN_COLOR, "Mean"),
                                             ("p95_latency_us", P95_COLOR, "p95")], 1000)
    label_changes(right, summaries, "mean_latency_us", ends)
    style(right, "(b) Latency of the accepted requests", "Latency (ms)")
    legend(right)

    save(fig, out, "realistic_network")
    return network_table(profiles, summaries)


# main

def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    results_dir, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    plt.rcParams.update({
        "font.family": "DejaVu Sans",
        "font.size": 9,
        "axes.titlesize": 9,
        "pdf.fonttype": 42,
        "figure.constrained_layout.wspace": 0.08,
    })

    results = {}
    for key, _ in SCENARIOS:
        rows = read_rows(results_dir / f"{key}.csv")
        if rows:
            results[key] = summarize(rows)

    report = ["## Attacks (averages over the seeds)", "", attack_table(results), "",
              "When a scenario is not LIVE, the latency and per-request columns only describe "
              "the few requests that were accepted: do not compare them with the LIVE rows."]
    attack_figure(results, out)

    rows = read_rows(results_dir / "realistic_network.csv")
    if rows:
        report += ["", "## Realistic network (averages over the seeds)", "",
                   network_figure(rows, out)]

    text = "\n".join(report) + "\n"
    (out / "summary.md").write_text(text)
    print("\n" + text)
    return 0


if __name__ == "__main__":
    sys.exit(main())