# Copyright (c) 2026 Peter Fors
# SPDX-License-Identifier: MIT

import csv
from collections import defaultdict
from math import ceil
from pathlib import Path
from statistics import median

import matplotlib

matplotlib.use("Agg")

import matplotlib.pyplot as plt
from matplotlib.colors import LinearSegmentedColormap, Normalize
from matplotlib.patches import Patch
from matplotlib.ticker import MaxNLocator, PercentFormatter

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "benchmarks"
GRAPHS = ROOT / "graphs"
PALETTES = {
	"dark": dict(background="#0d1117", ink="#c9d1d9", muted="#9198a1", grid="#21262d", border="#3d444d", teal="#42ad9e", blue="#669fc5", slate="#778397", red="#c76b6b"),
	"light": dict(background="#ffffff", ink="#1f2328", muted="#4b5764", grid="#d8dee4", border="#798592", teal="#08776c", blue="#246399", slate="#536478", red="#a33b40"),
}
HOSTS = {"zen4": "Ryzen 9 7950X", "zen5": "Ryzen 9 9950X3D"}
RELEASE_HOSTS = {"zen5": "Ryzen 9 9950X3D", "zen4": "Ryzen 9 7950X", "rocketlake": "Core i5-11500"}
COMPILERS = {"gcc14": "GCC 14.4.1", "gcc15": "GCC 15.3.0", "gcc16": "GCC 16.2.1", "clang21": "Clang 21.1.8", "clang22": "Clang 22.1.8", "clang23": "Clang 23.1.5"}
CODECS = [("ff", "fflz4 0a5b061", "teal"), ("ref", "LZ4 v1.11.1", "slate")]
RAW_FOOT = "GCC 16.2.1 and Clang 23.1.5  ·  -O2 -march=x86-64-v3, tuned per CPU  ·  Median of three interleaved runs"
RELEASE_FOOT = "GCC 16.2.0 and Clang 23.1.8  ·  -O2 -march=x86-64-v3, tuned per CPU  ·  Ratios of three-run medians"
RELEASE_COMPARISONS = [
	("fflz4_old_mb_s", "lz4_111_mb_s", "Older fflz4 vs LZ4 v1.11.1", "blue"),
	("lz4_112_mb_s", "lz4_111_mb_s", "LZ4 v1.12.0 vs v1.11.1", "slate"),
	("fflz4_new_mb_s", "lz4_112_mb_s", "Current fflz4 vs LZ4 v1.12.0", "teal"),
]


def records(path):
	with path.open(newline="") as source:
		return list(csv.DictReader(source))


def raw_rates():
	values = defaultdict(list)
	for host in HOSTS:
		for r in records(DATA / f"raw-{host}-folded.csv"):
			key = (host, r["workload"], r["block"], r["compiler"], r["operation"], r["codec"])
			values[key].append(float(r["mb_s"]) / 1000)
	return {key: median(samples) for key, samples in values.items()}


def matrix_values(baseline):
	files, cells = defaultdict(list), defaultdict(list)
	for host in HOSTS:
		for r in records(DATA / "silesia-compiler-matrix" / f"{baseline}-{host}-folded.csv"):
			key = (host, r["compiler"], r["opt"], r["block_kib"], r["file"])
			files[key].append(100 * (float(r["fflz4_mb_s"]) / float(r["lz4_mb_s"]) - 1))
	for key, pairs in files.items():
		cells[key[:-1]].append(median(pairs))
	return {key: median(files) for key, files in cells.items()}


def release_changes():
	return {
		(r["host"], r["compiler"], r["workload"]): [
			100 * (float(r[numerator]) / float(r[denominator]) - 1)
			for numerator, denominator, _, _ in RELEASE_COMPARISONS
		]
		for r in records(DATA / "lz4-release-comparison.csv")
	}


def heading(fig, title, subtitle):
	fig.text(.035, .967, title, weight="bold", size=19, va="top")
	fig.text(.035, .967 - .35 / fig.get_figheight(), subtitle, color=plt.rcParams["xtick.color"], size=10, va="top")


def finish(fig, filename, footer, theme):
	fig.text(.035, .026, footer, color=PALETTES[theme]["muted"], size=8.5)
	path = GRAPHS / filename
	if theme == "light":
		path = path.with_stem(f"{path.stem}-light")
	metadata = {"Date": None} if path.suffix == ".svg" else {}
	fig.savefig(path, dpi=160, metadata=metadata)
	if path.suffix == ".svg":
		lines = path.read_text(encoding="utf-8").splitlines()
		path.write_text("".join(line.rstrip() + "\n" for line in lines), encoding="utf-8")
	plt.close(fig)


def matrix_chart(values, scale, baseline, theme):
	palette = PALETTES[theme]
	fig, axes = plt.subplots(1, 2, figsize=(11.5, 5.4), sharey=True)
	fig.subplots_adjust(left=.116, right=.985, bottom=.24, top=.75, wspace=.10)
	name = "LZ4" if baseline == "stock" else "LZ4 with patch 0001"
	heading(fig, f"Silesia compression throughput vs {name}", "fflz4 0a5b061 and LZ4 707de205aac1  ·  CPU boost enabled  ·  32-byte branch boundaries")
	colors = LinearSegmentedColormap.from_list("throughput", [palette["red"], palette["grid"], palette["teal"]])
	norm = Normalize(-scale, scale)
	columns = [(opt, block) for opt in ("O2", "O3") for block in ("4", "64")]
	for ax, (host, cpu) in zip(axes, HOSTS.items()):
		grid = [[values[host, cc, opt, block] for opt, block in columns] for cc in COMPILERS]
		im = ax.imshow(grid, cmap=colors, norm=norm, aspect="auto")
		ax.set_title(f"{cpu}  ·  Zen {host[-1]}", loc="left", size=12, weight="bold", pad=9)
		ax.set_yticks(range(6), COMPILERS.values())
		ax.set_xticks(range(4), [f"-{o}\n{b} KiB" for o, b in columns])
		for i, row in enumerate(grid):
			for j, v in enumerate(row):
				red, green, blue, _ = colors(norm(v))
				luminance = sum(weight * ((component + .055) / 1.055) ** 2.4 for weight, component in zip((.2126, .7152, .0722), (red, green, blue)))
				ink = "#ffffff" if luminance < .18 else "#000000"
				ax.text(j, i, f"{v:+.1f}%", ha="center", va="center", weight="bold", color=ink)
		for y in range(5):
			ax.axhline(y + .5, color=palette["border"] if y == 2 else palette["background"], lw=1.1)
		for x in range(3):
			ax.axvline(x + .5, color=palette["background"], lw=1)
	bar = fig.colorbar(im, cax=fig.add_axes([.116, .11, .33, .02]), orientation="horizontal", ticks=[-scale, 0, scale], format=PercentFormatter(100, decimals=0))
	bar.outline.set_visible(False)
	fig.text(.48, .115, "Encoded input throughput change  ·  Positive favors fflz4", va="center", size=9)
	filename = "fflz4-vs-lz4-matrix.png" if baseline == "stock" else "fflz4-vs-lz4-0001-matrix.png"
	finish(fig, filename, "Compiler versions at left  ·  Median across 12 files of per-file median changes from three paired lzbench runs", theme)


def grouped_chart(rates, name, title, cases, labels, xlabel, theme):
	palette = PALETTES[theme]
	fig, axes = plt.subplots(1, 2, figsize=(11.5, 6.4), sharex=True, sharey=True)
	fig.subplots_adjust(left=.21, right=.973, bottom=.153, top=.756, wspace=.10)
	heading(fig, title, "Ryzen 9 7950X and 9950X3D  ·  CPU boost enabled  ·  Single-threaded raw blocks")
	handles = [Patch(color=palette[color], label=label) for _, label, color in CODECS]
	fig.legend(handles=handles, loc="upper left", bbox_to_anchor=(.034, .863), frameon=False, ncol=2, borderaxespad=0)
	maximum = max(rates[(h, *case, c)] for h in HOSTS for case in cases for c, _, _ in CODECS)
	for ax, (host, cpu) in zip(axes, HOSTS.items()):
		for i, (codec, _, color) in enumerate(CODECS):
			values = [rates[(host, *case, codec)] for case in cases]
			bars = ax.barh([j + (i - .5) * .32 for j in range(len(cases))], values, height=.28, color=palette[color])
			ax.bar_label(bars, labels=[f"{v:.2f}" if v < 10 else f"{v:.1f}" for v in values], padding=3, fontsize=9)
		ax.set_title(cpu, size=12, weight="bold")
		ax.set_yticks(range(len(labels)), labels, fontsize=9)
		ax.set_ylim(len(labels) - .52, -.55)
		ax.set_xlim(0, maximum * 1.18)
		ax.xaxis.set_major_locator(MaxNLocator(5))
		ax.grid(axis="x")
		ax.set_xlabel(xlabel)
	finish(fig, name, RAW_FOOT, theme)


def release_chart(changes, filename, title, subtitle, workloads, theme):
	palette = PALETTES[theme]
	builds = [(host, cc, f"{cpu} · {name}") for host, cpu in RELEASE_HOSTS.items() for cc, name in (("gcc", "GCC"), ("clang", "Clang"))]
	values = [value for workload, _ in workloads for host, cc, _ in builds for value in changes[host, cc, workload]]
	low = min(min(values), 0)
	high = max(values)
	span = high - low
	left = low - span * .045
	ticks = [tick for tick in MaxNLocator(5, integer=True).tick_values(low, high) if left <= tick <= high]

	fig, axes = plt.subplots(1, len(workloads), figsize=(11.5, 6.3), sharex=True, sharey=True, squeeze=False)
	fig.subplots_adjust(left=.188, right=.975, bottom=.142, top=.759, wspace=.13)
	heading(fig, title, subtitle + "  ·  One thread  ·  CPU boost enabled")
	handles = [Patch(color=palette[color], label=label) for _, _, label, color in RELEASE_COMPARISONS]
	fig.legend(handles=handles, loc="upper left", bbox_to_anchor=(.035, .85), frameon=False, ncol=3, borderaxespad=0)
	for ax, (workload, label) in zip(axes[0], workloads):
		ax.set_title(label, loc="left", size=11, weight="bold", pad=9)
		for i, (host, cc, _) in enumerate(builds):
			for series, value in enumerate(changes[host, cc, workload]):
				y = i + (series - 1) * .226
				color = palette["red"] if value < -.05 else palette[RELEASE_COMPARISONS[series][3]]
				ax.barh(y, value, height=.194, color=color)
				change = f"{value:+.1f}%" if abs(value) >= .05 else "0.0%"
				ax.text(.982, y, change, transform=ax.get_yaxis_transform(), va="center", ha="right", size=9, color=color, weight="bold")
		for y in (1.5, 3.5):
			ax.axhline(y, color=palette["grid"], lw=.9)
		ax.axvline(0, color=palette["muted"], ls="--", lw=.9)
		ax.set_yticks(range(len(builds)), [label for _, _, label in builds])
		ax.set_ylim(len(builds) - .55, -.45)
		ax.set_xlim(left, high + span * .235)
		ax.set_xticks(ticks)
		ax.xaxis.set_major_formatter(PercentFormatter(100, decimals=0))
		ax.grid(axis="x")
	fig.supxlabel("Throughput change", y=.078, size=10)
	finish(fig, filename, RELEASE_FOOT, theme)


def main():
	GRAPHS.mkdir(exist_ok=True)
	for side in ("left", "right", "top", "bottom"):
		plt.rcParams[f"axes.spines.{side}"] = False
	matrices = {b: matrix_values(b) for b in ("stock", "patch-0001")}
	scale = 5 * ceil(max(abs(v) for m in matrices.values() for v in m.values()) / 5)
	rates = raw_rates()
	changes = release_changes()
	cases = [("repeat13", "64", "gcc", "compress"), ("repeat4k", "256", "gcc", "compress"), ("repeat8k", "whole", "gcc", "compress"), ("random", "4", "gcc", "compress"), ("repeat4k", "whole", "clang", "decompress"), ("zero", "256", "clang", "decompress")]
	labels = ["13-byte repeat\nGCC encode · 64 KiB", "4 KiB repeat\nGCC encode · 256 KiB", "8 KiB repeat\nGCC encode · whole input", "Pseudorandom\nGCC encode · 4 KiB", "4 KiB repeat\nClang decode · whole input", "All zeroes\nClang decode · 256 KiB"]
	for theme, palette in PALETTES.items():
		plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 10, "text.color": palette["ink"], "axes.labelcolor": palette["ink"], "axes.facecolor": palette["background"], "figure.facecolor": palette["background"], "axes.edgecolor": palette["border"], "xtick.color": palette["muted"], "ytick.color": palette["ink"], "grid.color": palette["grid"], "axes.axisbelow": True, "xtick.major.size": 0, "ytick.major.size": 0, "svg.hashsalt": "fflz4", "svg.fonttype": "none"})
		for baseline, values in matrices.items():
			matrix_chart(values, scale, baseline, theme)
		grouped_chart(rates, "fflz4-synthetic-throughput.png", "Synthetic input throughput", cases, labels, "Uncompressed GB/s", theme)
		for operation, title in (("encode", "Silesia raw encoding"), ("decode", "Silesia raw decoding")):
			workloads = [(f"whole-{operation}", "Whole input"), (f"64KiB-{operation}", "64 KiB blocks")]
			release_chart(changes, f"fflz4-silesia-{operation}.png", title, "LZ4 release comparison", workloads, theme)
		xray_workloads = [("xray-encode", "256 KiB encoding"), ("xray-decode", "256 KiB decoding")]
		release_chart(changes, "fflz4-xray.svg", "X-ray raw blocks", "LZ4 release comparison", xray_workloads, theme)
		release_chart(changes, "fflz4-silesia-frame.svg", "Silesia frame throughput", "LZ4 release comparison", [("frame", "64 KiB independent blocks · Content checksum · Encode and decode")], theme)


if __name__ == "__main__":
	main()
