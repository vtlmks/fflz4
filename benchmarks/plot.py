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
BACKGROUND, INK, MUTED, GRID, BORDER = "#0d1117", "#c9d1d9", "#9198a1", "#21262d", "#3d444d"
TEAL, BLUE, SLATE, RED = "#42ad9e", "#669fc5", "#778397", "#c76b6b"
HOSTS = {"zen4": "Ryzen 9 7950X", "zen5": "Ryzen 9 9950X3D"}
COMPILERS = {"gcc14": "GCC 14.4.1", "gcc15": "GCC 15.3.0", "gcc16": "GCC 16.2.1", "clang21": "Clang 21.1.8", "clang22": "Clang 22.1.8", "clang23": "Clang 23.1.5"}
CODECS = [("ff", "fflz4", TEAL), ("ref", "LZ4 v1.11.1", SLATE)]
RAW_FOOT = "GCC 16.2.1 and Clang 23.1.5  ·  -O2 -march=x86-64-v3, tuned per CPU  ·  Median of three interleaved runs"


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


def heading(fig, title, subtitle):
	fig.text(.035, .967, title, weight="bold", size=19, va="top")
	fig.text(.035, .967 - .35 / fig.get_figheight(), subtitle, color=MUTED, size=10, va="top")


def finish(fig, filename, footer):
	fig.text(.035, .026, footer, color=MUTED, size=8.5)
	metadata = {"Date": None} if filename.endswith(".svg") else {}
	fig.savefig(ROOT / filename, dpi=160, metadata=metadata)
	plt.close(fig)


def matrix_chart(values, scale, baseline):
	fig, axes = plt.subplots(1, 2, figsize=(11.5, 5.4), sharey=True)
	fig.subplots_adjust(left=.116, right=.985, bottom=.24, top=.75, wspace=.10)
	name = "LZ4" if baseline == "stock" else "LZ4 with patch 0001"
	heading(fig, f"Silesia compression throughput vs {name}", "Ryzen 9 7950X and 9950X3D  ·  CPU boost enabled  ·  32-byte branch boundaries")
	colors = LinearSegmentedColormap.from_list("throughput", [RED, GRID, TEAL])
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
				ax.text(j, i, f"{v:+.1f}%", ha="center", va="center", weight="bold", color=BACKGROUND if abs(v) > scale * .58 else INK)
		for y in range(5):
			ax.axhline(y + .5, color=BORDER if y == 2 else BACKGROUND, lw=1.1)
		for x in range(3):
			ax.axvline(x + .5, color=BACKGROUND, lw=1)
	bar = fig.colorbar(im, cax=fig.add_axes([.116, .11, .33, .02]), orientation="horizontal", ticks=[-scale, 0, scale], format=PercentFormatter(100, decimals=0))
	bar.outline.set_visible(False)
	fig.text(.48, .115, "Encoded input throughput change  ·  Positive favors fflz4", va="center", size=9)
	filename = "fflz4-vs-lz4-matrix.png" if baseline == "stock" else "fflz4-vs-lz4-0001-matrix.png"
	finish(fig, filename, "Compiler versions at left  ·  Median across 12 files of per-file median changes from three paired lzbench runs")


def grouped_chart(rates, name, title, cases, labels, xlabel):
	fig, axes = plt.subplots(1, 2, figsize=(11.5, 6.4), sharex=True, sharey=True)
	fig.subplots_adjust(left=.21, right=.973, bottom=.153, top=.756, wspace=.10)
	heading(fig, title, "Ryzen 9 7950X and 9950X3D  ·  CPU boost enabled  ·  Single-threaded raw blocks")
	handles = [Patch(color=color, label=label) for _, label, color in CODECS]
	fig.legend(handles=handles, loc="upper left", bbox_to_anchor=(.034, .863), frameon=False, ncol=2, borderaxespad=0)
	maximum = max(rates[(h, *case, c)] for h in HOSTS for case in cases for c, _, _ in CODECS)
	for ax, (host, cpu) in zip(axes, HOSTS.items()):
		for i, (codec, _, color) in enumerate(CODECS):
			values = [rates[(host, *case, codec)] for case in cases]
			bars = ax.barh([j + (i - .5) * .32 for j in range(len(cases))], values, height=.28, color=color)
			ax.bar_label(bars, labels=[f"{v:.2f}" if v < 10 else f"{v:.1f}" for v in values], padding=3, fontsize=9)
		ax.set_title(cpu, size=12, weight="bold")
		ax.set_yticks(range(len(labels)), labels, fontsize=9)
		ax.set_ylim(len(labels) - .52, -.55)
		ax.set_xlim(0, maximum * 1.18)
		ax.xaxis.set_major_locator(MaxNLocator(5))
		ax.grid(axis="x")
		ax.set_xlabel(xlabel)
	finish(fig, name, RAW_FOOT)


def xray_chart(rates):
	fig, ax = plt.subplots(figsize=(11.5, 4))
	fig.subplots_adjust(left=.13, right=.74, bottom=.28, top=.67)
	heading(fig, "X-ray compression throughput vs LZ4 v1.11.1", "256 KiB blocks  ·  Ryzen 9 7950X and 9950X3D  ·  CPU boost enabled")
	for i, ((host, cpu), color) in enumerate(zip(HOSTS.items(), (BLUE, TEAL))):
		for j, cc in enumerate(("gcc", "clang")):
			key = (host, "x-ray", "256", cc, "compress")
			ref, ff = rates[(*key, "ref")], rates[(*key, "ff")]
			gain = 100 * (ff / ref - 1)
			y = j + (i - .5) * .32
			ax.barh(y, gain, height=.27, color=color, label=cpu if j == 0 else None)
			for x, value in ((.805, f"{gain:+.1f}%"), (.89, f"{ref:.3f}"), (.97, f"{ff:.3f}")):
				ax.annotate(value, (x, y), xycoords=(fig.transFigure, ax.transData), va="center", ha="right", size=10)
	for x, title in ((.805, "Change"), (.89, "LZ4 GB/s"), (.97, "fflz4 GB/s")):
		fig.text(x, .692, title, ha="right", size=9, weight="bold")
	fig.legend(loc="upper left", bbox_to_anchor=(.035, .84), frameon=False, ncol=2, borderaxespad=0)
	ax.set_yticks([0, 1], ["GCC -O2", "Clang -O2"])
	ax.set_ylim(1.48, -.48)
	ax.grid(axis="x")
	ax.axhline(.5, color=BORDER, lw=.7)
	ax.axvline(0, color=MUTED, ls="--", lw=.9, clip_on=False)
	ax.xaxis.set_major_formatter(PercentFormatter(100, decimals=0))
	ax.set_xlabel("Encoded input throughput change")
	finish(fig, "fflz4-xray.svg", RAW_FOOT)


def main():
	plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 10, "text.color": INK, "axes.labelcolor": INK, "axes.facecolor": BACKGROUND, "figure.facecolor": BACKGROUND, "axes.edgecolor": BORDER, "xtick.color": MUTED, "ytick.color": INK, "grid.color": GRID, "axes.axisbelow": True, "xtick.major.size": 0, "ytick.major.size": 0, "svg.hashsalt": "fflz4", "svg.fonttype": "none"})
	for side in ("left", "right", "top", "bottom"):
		plt.rcParams[f"axes.spines.{side}"] = False
	matrices = {b: matrix_values(b) for b in ("stock", "patch-0001")}
	scale = 5 * ceil(max(abs(v) for m in matrices.values() for v in m.values()) / 5)
	for b, values in matrices.items():
		matrix_chart(values, scale, b)
	rates = raw_rates()
	for op, title, quantity in (("compress", "Silesia encoding throughput", "Encoded input GB/s"), ("decompress", "Silesia decoding throughput", "Decoded output GB/s")):
		cases = [("silesia", b, cc, op) for cc in ("gcc", "clang") for b in ("4", "16", "64", "256", "whole")]
		labels = [f"{cc.title() if cc == 'clang' else 'GCC'}  ·  " + ("whole input" if b == "whole" else f"{b} KiB") for _, b, cc, _ in cases]
		grouped_chart(rates, f"fflz4-silesia-{'encode' if op == 'compress' else 'decode'}.png", title, cases, labels, quantity)
	cases = [("repeat13", "64", "gcc", "compress"), ("repeat4k", "256", "gcc", "compress"), ("repeat8k", "whole", "gcc", "compress"), ("random", "4", "gcc", "compress"), ("repeat4k", "whole", "clang", "decompress"), ("zero", "256", "clang", "decompress")]
	labels = ["13-byte repeat\nGCC encode · 64 KiB", "4 KiB repeat\nGCC encode · 256 KiB", "8 KiB repeat\nGCC encode · whole input", "Pseudorandom\nGCC encode · 4 KiB", "4 KiB repeat\nClang decode · whole input", "All zeroes\nClang decode · 256 KiB"]
	grouped_chart(rates, "fflz4-synthetic-throughput.png", "Synthetic input throughput", cases, labels, "Uncompressed GB/s")
	xray_chart(rates)


if __name__ == "__main__":
	main()
