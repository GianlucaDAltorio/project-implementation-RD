# Results chart for the Gate 2 talk: measured rates against the limits fixed before testing.
# Run from this folder: python make_results_chart.py  (writes results-vs-thresholds.pdf and .svg)
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

TEAL, TEXT, MUTED, LINE = "#2CC6D3", "#FFFFFF", "#A7B8C6", "#2E4A60"
CM = 1 / 2.54

plt.rcParams.update({
    "font.family": ["Poppins", "DejaVu Sans"], "font.size": 7,
    "text.color": MUTED, "axes.labelcolor": MUTED, "xtick.color": MUTED, "ytick.color": MUTED,
    "axes.edgecolor": LINE, "axes.linewidth": 0.6,
    "axes.spines.top": False, "axes.spines.right": False,
    "axes.grid": True, "axes.grid.axis": "y", "grid.color": LINE, "grid.linewidth": 0.4, "grid.alpha": 0.6,
    "savefig.transparent": True, "savefig.bbox": "tight", "savefig.pad_inches": 0.03,
    "pdf.fonttype": 42, "svg.fonttype": "none",
})

# v3 worn trials: 0/20 falls missed, 5/20 non-falls alarmed, 3/34 alerts over 25 s
labels = ["Falls missed\n0 of 20\nlimit ≤ 5%", "False alarms\n5 of 20\nlimit < 10%", "Alerts over 25 s\n3 of 34\nlimit: 0 of 34"]
measured = [0 / 20 * 100, 5 / 20 * 100, 3 / 34 * 100]
limits = [5, 10, 0]
value_text = ["0%", "25%", "8.8%"]

fig, ax = plt.subplots(figsize=(7.4 * CM, 4.8 * CM))
ax.bar(range(3), measured, width=0.5, color=TEAL)
for i in range(3):
    ax.hlines(limits[i], i - 0.38, i + 0.38, colors=TEXT, linewidth=1.2, linestyles=(0, (3, 2)), zorder=3)
    ax.text(i, max(measured[i], limits[i]) + 1.2, value_text[i], color=TEAL, ha="center", fontsize=7.5, fontweight="bold")
ax.plot([], [], color=TEXT, lw=1.2, ls=(0, (3, 2)), label="limit (fixed before testing)")
ax.legend(loc="upper left", frameon=False, fontsize=5.5, labelcolor=TEXT, handlelength=2)
ax.set_xticks(range(3))
ax.set_xticklabels(labels)
ax.set_ylim(0, 32)
ax.set_ylabel("Rate (%)")
ax.tick_params(axis="x", length=0)
fig.savefig("results-vs-thresholds.pdf")
fig.savefig("results-vs-thresholds.svg")
