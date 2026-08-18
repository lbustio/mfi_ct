import csv
import json
import math
import os
import statistics
import sys
from collections import Counter, defaultdict

from scipy.stats import wilcoxon


def read_rows(path):
    with open(path, newline="", encoding="utf-8-sig") as handle:
        return list(csv.DictReader(handle))


def holm_adjust(pvalues):
    ordered = sorted(pvalues.items(), key=lambda item: item[1])
    adjusted = {}
    running = 0.0
    total = len(ordered)
    for index, (key, value) in enumerate(ordered):
        candidate = min(1.0, (total - index) * value)
        running = max(running, candidate)
        adjusted[key] = running
    return adjusted


old_root, new_root, output_dir = sys.argv[1:4]
os.makedirs(output_dir, exist_ok=True)
old_rows = read_rows(os.path.join(old_root, "zero_block_results.csv"))
new_rows = read_rows(os.path.join(new_root, "zero_block_results.csv"))
rows = old_rows + new_rows

expected_fields = list(old_rows[0].keys())
assert list(new_rows[0].keys()) == expected_fields
assert len(rows) == 480
assert len({row["configuration"] for row in rows}) == 24
assert all(count == 10 for count in Counter(
    (row["configuration"], row["policy"]) for row in rows
).values())

manifest_hashes = []
for root in (old_root, new_root):
    with open(os.path.join(root, "campaign_manifest.json"), encoding="utf-8-sig") as handle:
        manifest = json.load(handle)
    manifest_hashes.append((manifest["executable_discard_sha256"],
                            manifest["executable_keep_sha256"]))
assert manifest_hashes[0] == manifest_hashes[1]
assert {row["executable_sha256"] for row in rows if row["policy"] == "discard"} == {manifest_hashes[0][0]}
assert {row["executable_sha256"] for row in rows if row["policy"] == "keep"} == {manifest_hashes[0][1]}

grouped = defaultdict(dict)
for row in rows:
    grouped[(row["configuration"], int(row["run"]))][row["policy"]] = row

hash_mismatches = 0
for pair in grouped.values():
    assert set(pair) == {"discard", "keep"}
    hash_mismatches += pair["discard"]["mfi_sha256"] != pair["keep"]["mfi_sha256"]
    assert pair["discard"]["maximal_count"] == pair["keep"]["maximal_count"]
    assert pair["discard"]["generated_nonzero_words"] == pair["keep"]["generated_nonzero_words"]
assert hash_mismatches == 0

metrics = ["mining_seconds", "measured_total_seconds"]
tests = {metric: {} for metric in metrics}
summaries = {}

for configuration in sorted({row["configuration"] for row in rows}):
    pairs = [grouped[(configuration, run)] for run in range(1, 11)]
    first = pairs[0]["discard"]
    summary = {
        "configuration": configuration,
        "dataset": first["dataset"].replace(".dat", ""),
        "relative_support": float(first["relative_support"]),
        "absolute_min_support": int(first["absolute_min_support"]),
        "maximal_count": int(first["maximal_count"]),
    }
    for metric in metrics:
        discard = [float(pair["discard"][metric]) for pair in pairs]
        keep = [float(pair["keep"][metric]) for pair in pairs]
        differences = [k - d for d, k in zip(discard, keep)]
        result = wilcoxon(differences, alternative="two-sided", method="exact")
        tests[metric][configuration] = float(result.pvalue)
        prefix = "mining" if metric == "mining_seconds" else "total"
        summary.update({
            f"{prefix}_discard_mean": statistics.mean(discard),
            f"{prefix}_discard_sd": statistics.stdev(discard),
            f"{prefix}_keep_mean": statistics.mean(keep),
            f"{prefix}_keep_sd": statistics.stdev(keep),
            f"{prefix}_speedup_keep_over_discard": statistics.mean(keep) / statistics.mean(discard),
            f"{prefix}_discard_wins": sum(value > 0 for value in differences),
            f"{prefix}_ties": sum(value == 0 for value in differences),
            f"{prefix}_wilcoxon_w": float(result.statistic),
            f"{prefix}_p_raw": float(result.pvalue),
        })

    discard_mechanism = pairs[0]["discard"]
    keep_mechanism = pairs[0]["keep"]
    examined_discard = int(discard_mechanism["support_words_examined"])
    examined_keep = int(keep_mechanism["support_words_examined"])
    summary.update({
        "words_examined_discard": examined_discard,
        "words_examined_keep": examined_keep,
        "words_examined_reduction_pct": 100.0 * (1.0 - examined_discard / examined_keep),
        "generated_nonzero_words": int(discard_mechanism["generated_nonzero_words"]),
        "zero_words_propagated_keep": int(keep_mechanism["propagated_zero_words_stored"]),
    })
    summaries[configuration] = summary

for metric in metrics:
    adjusted = holm_adjust(tests[metric])
    prefix = "mining" if metric == "mining_seconds" else "total"
    for configuration, value in adjusted.items():
        summaries[configuration][f"{prefix}_p_holm"] = value
        summaries[configuration][f"{prefix}_significant_holm"] = value < 0.05

dataset_order = {"chess": 0, "connect": 1, "elpais": 2, "tdt": 3, "webdocs": 4, "kosarak": 5}
summary_rows = sorted(summaries.values(), key=lambda row: (
    dataset_order[row["dataset"]], -row["relative_support"]
))

with open(os.path.join(output_dir, "zero_block_raw_480.csv"), "w", newline="", encoding="utf-8") as handle:
    writer = csv.DictWriter(handle, fieldnames=expected_fields)
    writer.writeheader()
    writer.writerows(rows)

summary_fields = list(summary_rows[0].keys())
with open(os.path.join(output_dir, "zero_block_summary_24.csv"), "w", newline="", encoding="utf-8") as handle:
    writer = csv.DictWriter(handle, fieldnames=summary_fields)
    writer.writeheader()
    writer.writerows(summary_rows)

with open(os.path.join(output_dir, "zero_block_summary_24.json"), "w", encoding="utf-8") as handle:
    json.dump(summary_rows, handle, indent=2)

overview = {
    "raw_rows": len(rows),
    "configurations": len(summary_rows),
    "paired_comparisons": len(grouped),
    "hash_mismatches": hash_mismatches,
    "discard_executable_sha256": manifest_hashes[0][0],
    "keep_executable_sha256": manifest_hashes[0][1],
    "mining_significant_holm": [row["configuration"] for row in summary_rows if row["mining_significant_holm"]],
    "total_significant_holm": [row["configuration"] for row in summary_rows if row["total_significant_holm"]],
}
with open(os.path.join(output_dir, "zero_block_overview.json"), "w", encoding="utf-8") as handle:
    json.dump(overview, handle, indent=2)
print(json.dumps(overview, indent=2))
