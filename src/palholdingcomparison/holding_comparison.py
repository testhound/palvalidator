#!/usr/bin/env python3
# Copyright (C) MKC Associates, LLC - All Rights Reserved
# Unauthorized copying of this file, via any medium is strictly prohibited
# Proprietary and confidential

"""
hp_comparison.py

Compare two validation-pipeline log files (a baseline HP=8/8 run and a
candidate HP run) and produce an adoption verdict for the HP change.

The validation pipeline writes a textual log with per-pyramid-level
metrics including Regular and MetaSel bootstrap lower bounds, drawdown
UB, MAR ratio, and others. This script extracts those metrics from
both logs, lays them out side-by-side per pyramid level, and applies
a decision rule to produce an ADOPT / DO NOT ADOPT verdict.

Default decision rule (refined Option B):
  - MetaSel LB at the recommended pyramid level must improve by at least
    `--metasel-improvement-pp` (default: 2.0) percentage points.
  - MetaSel LB at any non-recommended pyramid level must not degrade by
    more than `--max-other-level-degradation-pp` (default: 1.0) percentage
    points.
  - Drawdown UB at the recommended pyramid level must not worsen by more
    than `--max-drawdown-worsening-pp` (default: 0.5) percentage points.

Usage:

    python3 hp_comparison.py \
        --ticker FXI \
        --baseline-log FXI_HP_8_8.txt \
        --candidate-log FXI_HP_8_6.txt \
        --baseline-hp-long 8 --baseline-hp-short 8 \
        --candidate-hp-long 8 --candidate-hp-short 6

For batch processing across many tickers, see --output-csv which
appends one row per comparison to a CSV file (auto-creates with header).

Multiple comparisons can be aggregated into a single roll-up table by
running the script repeatedly with the same --output-csv path.
"""

from __future__ import annotations

import argparse
import csv
import re
import sys
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path


# ===========================================================================
# Data structures
# ===========================================================================

@dataclass
class PyramidLevelMetrics:
    """Metrics for a single pyramid level extracted from a validation log."""
    level: int
    description: str
    trades: int = 0
    annualized_lb_regular_pct: float = 0.0   # Regular bootstrap GM LB
    annualized_lb_metasel_pct: float = 0.0   # MetaSel selection-aware LB
    drawdown_ub_pct: float = 0.0
    loss_streak_ub: int = 0
    future_month_bound_pct: float = 0.0
    mar_ratio: float = 0.0
    required_return_pct: float = 0.0
    median_slice_lb_pct: float = 0.0
    overall_pass: bool = False


@dataclass
class ValidationLog:
    """Parsed contents of a validation pipeline log file."""
    log_path: Path
    survivors_total: int = 0
    long_short_config: str = ""              # e.g., "long=8, short=6 (asymmetric)"
    levels: list[PyramidLevelMetrics] = field(default_factory=list)
    recommended_level: int = -1              # the best-performing level

    def get_level(self, level: int) -> PyramidLevelMetrics | None:
        """Find a specific pyramid level, returning None if absent."""
        for lvl in self.levels:
            if lvl.level == level:
                return lvl
        return None


@dataclass
class DecisionRuleResult:
    """Outcome of applying the decision rule to a comparison."""
    verdict: str                             # "ADOPT", "DO NOT ADOPT", "ERROR"
    primary_criterion_met: bool = False
    other_levels_robust: bool = False
    drawdown_acceptable: bool = False
    rationale: list[str] = field(default_factory=list)


# ===========================================================================
# Parsing
# ===========================================================================

def parse_validation_log(log_path: Path) -> ValidationLog:
    """
    Parse a validation pipeline log file. Returns a ValidationLog with
    the survivor count, the holding-period config string, and the per-
    pyramid-level metrics.

    The parser is forgiving: it extracts what it can find and returns
    empty/zero values for anything it doesn't recognize. If the log is
    fundamentally malformed, the caller should detect this by checking
    that levels is non-empty.

    The full validation pipeline log typically contains substantial
    per-strategy bootstrap logging *before* the MetaStrategy section.
    This parser seeks to the first occurrence of the MetaStrategy
    marker line ("[Meta] Building unified PalMetaStrategy from N
    survivors...") and parses only the content from that point onward,
    so it works correctly on full unedited validation logs as well as
    on logs that have been manually trimmed to the MetaStrategy section.
    """
    full_text = log_path.read_text()

    # Locate the MetaStrategy section. The marker "[Meta] Building unified
    # PalMetaStrategy from N survivors..." is unique to that section and
    # appears at its start. If absent, the log doesn't contain a parseable
    # MetaStrategy section and we'll return an empty ValidationLog (the
    # caller checks levels non-empty before proceeding).
    meta_marker = re.search(
        r"\[Meta\]\s+Building unified PalMetaStrategy from\s+\d+\s+survivors",
        full_text,
    )
    if meta_marker:
        text = full_text[meta_marker.start():]
    else:
        # No marker found — fall back to the full text. This preserves
        # backward compatibility with logs that have been manually
        # trimmed and may not retain the marker line, while still
        # producing a sensible result if the marker is simply missing.
        text = full_text

    log = ValidationLog(log_path=log_path)

    # Survivors: e.g., "Building unified PalMetaStrategy from 81 survivors..."
    m = re.search(r"from\s+(\d+)\s+survivors", text)
    if m:
        log.survivors_total = int(m.group(1))

    # HP config: e.g., "Meta max holding period: 8 bars (symmetric)"
    #             or:  "Meta max holding period: long=8 bars, short=6 bars (asymmetric)"
    m = re.search(r"Meta max holding period:\s*([^\n]+)", text)
    if m:
        log.long_short_config = m.group(1).strip()

    # Split log into per-pyramid-level sections. Each section starts with
    # "[Meta] Pyramid Level N (...)" and continues until the next
    # "[Meta] Pyramid Level..." or end-of-file.
    level_pattern = re.compile(
        r"\[Meta\] Pyramid Level (\d+) \(([^)]+)\)(.*?)(?=\[Meta\] Pyramid Level|\Z)",
        re.DOTALL,
    )
    for match in level_pattern.finditer(text):
        level_num = int(match.group(1))
        description = match.group(2).strip()
        section = match.group(3)

        metrics = PyramidLevelMetrics(level=level_num, description=description)

        # Trades: from "BCa on ... over N trades"
        m = re.search(r"over\s+(\d+)\s+trades", section)
        if m:
            metrics.trades = int(m.group(1))

        # Regular bootstrap GM LB: "Annualized Lower Bound (GeoMean, compounded): N%"
        m = re.search(
            r"Annualized Lower Bound \(GeoMean.*?\):\s*([\d.]+)%",
            section,
        )
        if m:
            metrics.annualized_lb_regular_pct = float(m.group(1))

        # MetaSel LB: "[MetaSel] Selection-aware bootstrap ...: Ann GM LB=N.N% (PASS)"
        m = re.search(
            r"\[MetaSel\].*?Ann GM LB=([\d.]+)%",
            section,
        )
        if m:
            metrics.annualized_lb_metasel_pct = float(m.group(1))

        # Drawdown UB: "95.X% one-sided upper bound: N.N%"
        # (use last occurrence in section, since some logs print multiple)
        dd_matches = re.findall(
            r"95\.[\d]+%\s*one-sided upper bound:\s*([\d.]+)%",
            section,
        )
        if dd_matches:
            metrics.drawdown_ub_pct = float(dd_matches[-1])

        # Loss streak UB: "Max Consecutive Losing Trades (Upper Bound): N trades"
        m = re.search(
            r"Max Consecutive Losing Trades \(Upper Bound\):\s*(\d+)",
            section,
        )
        if m:
            metrics.loss_streak_ub = int(m.group(1))

        # Future month bound: "Monthly downside threshold (p=5%): -N.N%"
        m = re.search(
            r"Monthly downside threshold \(p=5%\):\s*(-?[\d.]+)%",
            section,
        )
        if m:
            metrics.future_month_bound_pct = float(m.group(1))

        # Required return: "Required Return (max(cost,riskfree)): N.N%"
        m = re.search(
            r"Required Return \(max\(cost,riskfree\)\):\s*([\d.]+)%",
            section,
        )
        if m:
            metrics.required_return_pct = float(m.group(1))

        # Median slice LB: from "[Slices] LBs (ann, %): a, b, c, d"
        m = re.search(
            r"\[Slices\] LBs \(ann,\s*%\):\s*([\d.,\s]+)",
            section,
        )
        if m:
            slice_vals = [float(x.strip()) for x in m.group(1).split(",")
                          if x.strip()]
            if slice_vals:
                # Median of the slice LBs
                sorted_slices = sorted(slice_vals)
                n = len(sorted_slices)
                if n % 2 == 0:
                    metrics.median_slice_lb_pct = (sorted_slices[n//2 - 1]
                                                   + sorted_slices[n//2]) / 2
                else:
                    metrics.median_slice_lb_pct = sorted_slices[n//2]

        # Overall PASS: "RESULT: ✓ Pyramid Level N PASSES"
        # (or possibly FAILS — we treat any non-PASS as fail)
        if re.search(rf"RESULT:.*Pyramid Level\s+{level_num}\s+PASSES",
                     section):
            metrics.overall_pass = True

        log.levels.append(metrics)

    # Recommended pyramid level: from "Best Performance: Pyramid Level N"
    m = re.search(r"Best Performance:\s*Pyramid Level\s+(\d+)", text)
    if m:
        log.recommended_level = int(m.group(1))
    else:
        # Fallback: if no explicit recommendation, use highest passing level
        passing = [lvl.level for lvl in log.levels if lvl.overall_pass]
        if passing:
            log.recommended_level = max(passing)

    # MAR ratio: parsed from the summary table at end of log.
    # "Pyramid Analysis Summary:" table has format
    # "          N | description | MAR | LB | future | streak | drawdown | required | pass/fail"
    summary_pattern = re.compile(
        r"^\s+(\d+)\s+\|\s+[^|]+\|\s+([\d.]+)\s+\|",
        re.MULTILINE,
    )
    mar_by_level = {}
    for m in summary_pattern.finditer(text):
        lvl_num = int(m.group(1))
        mar = float(m.group(2))
        mar_by_level[lvl_num] = mar
    for lvl in log.levels:
        if lvl.level in mar_by_level:
            lvl.mar_ratio = mar_by_level[lvl.level]

    return log


# ===========================================================================
# Decision rule
# ===========================================================================

def apply_decision_rule(
    baseline: ValidationLog,
    candidate: ValidationLog,
    metasel_improvement_pp: float,
    max_other_level_degradation_pp: float,
    max_drawdown_worsening_pp: float,
) -> DecisionRuleResult:
    """
    Apply the refined Option B decision rule.

    Rule:
      1. MetaSel LB at the candidate's recommended level must improve by
         at least metasel_improvement_pp.
      2. MetaSel LB at any other pyramid level must not degrade by more
         than max_other_level_degradation_pp.
      3. Drawdown UB at the candidate's recommended level must not worsen
         by more than max_drawdown_worsening_pp.

    All three must hold for ADOPT.
    """
    result = DecisionRuleResult(verdict="UNKNOWN")

    # Sanity checks
    if not baseline.levels or not candidate.levels:
        result.verdict = "ERROR"
        result.rationale.append(
            "One or both logs failed to parse pyramid levels."
        )
        return result

    if candidate.recommended_level < 0:
        result.verdict = "ERROR"
        result.rationale.append(
            "Candidate log does not specify a recommended pyramid level."
        )
        return result

    # Find the recommended level in both logs
    rec_level_num = candidate.recommended_level
    baseline_rec = baseline.get_level(rec_level_num)
    candidate_rec = candidate.get_level(rec_level_num)

    if baseline_rec is None or candidate_rec is None:
        result.verdict = "ERROR"
        result.rationale.append(
            f"Pyramid level {rec_level_num} not found in both logs."
        )
        return result

    # Criterion 1: primary MetaSel improvement at the recommended level
    metasel_delta = (candidate_rec.annualized_lb_metasel_pct
                     - baseline_rec.annualized_lb_metasel_pct)
    if metasel_delta >= metasel_improvement_pp:
        result.primary_criterion_met = True
        result.rationale.append(
            f"PASS: MetaSel LB at level {rec_level_num} improved by "
            f"{metasel_delta:+.2f}pp "
            f"(threshold: {metasel_improvement_pp:.2f}pp)."
        )
    else:
        result.primary_criterion_met = False
        result.rationale.append(
            f"FAIL: MetaSel LB at level {rec_level_num} changed by "
            f"{metasel_delta:+.2f}pp "
            f"(threshold for adopt: at least +{metasel_improvement_pp:.2f}pp)."
        )

    # Criterion 2: no severe degradation at other levels
    worst_degradation_pp = 0.0
    worst_degradation_level = None
    for cand_lvl in candidate.levels:
        if cand_lvl.level == rec_level_num:
            continue
        base_lvl = baseline.get_level(cand_lvl.level)
        if base_lvl is None:
            continue
        delta = (cand_lvl.annualized_lb_metasel_pct
                 - base_lvl.annualized_lb_metasel_pct)
        if delta < worst_degradation_pp:
            worst_degradation_pp = delta
            worst_degradation_level = cand_lvl.level

    if worst_degradation_pp >= -max_other_level_degradation_pp:
        result.other_levels_robust = True
        result.rationale.append(
            f"PASS: No other pyramid level shows MetaSel degradation > "
            f"{max_other_level_degradation_pp:.2f}pp "
            f"(worst: {worst_degradation_pp:+.2f}pp"
            + (f" at level {worst_degradation_level}"
               if worst_degradation_level is not None else "")
            + ")."
        )
    else:
        result.other_levels_robust = False
        result.rationale.append(
            f"FAIL: MetaSel degraded by {worst_degradation_pp:+.2f}pp "
            f"at level {worst_degradation_level} "
            f"(threshold: max {max_other_level_degradation_pp:.2f}pp)."
        )

    # Criterion 3: drawdown UB at recommended level not too much worse
    drawdown_delta = (candidate_rec.drawdown_ub_pct
                      - baseline_rec.drawdown_ub_pct)
    if drawdown_delta <= max_drawdown_worsening_pp:
        result.drawdown_acceptable = True
        result.rationale.append(
            f"PASS: Drawdown UB at level {rec_level_num} changed by "
            f"{drawdown_delta:+.2f}pp "
            f"(threshold: max +{max_drawdown_worsening_pp:.2f}pp)."
        )
    else:
        result.drawdown_acceptable = False
        result.rationale.append(
            f"FAIL: Drawdown UB at level {rec_level_num} worsened by "
            f"{drawdown_delta:+.2f}pp "
            f"(threshold: max +{max_drawdown_worsening_pp:.2f}pp)."
        )

    # Verdict
    if (result.primary_criterion_met
            and result.other_levels_robust
            and result.drawdown_acceptable):
        result.verdict = "ADOPT"
    else:
        result.verdict = "DO NOT ADOPT"

    return result


# ===========================================================================
# Reporting
# ===========================================================================

def render_comparison_table(
    baseline: ValidationLog,
    candidate: ValidationLog,
    baseline_label: str,
    candidate_label: str,
) -> str:
    """Render a markdown comparison table per pyramid level."""
    out = []
    out.append("## Side-by-side comparison\n")
    out.append(f"**Baseline:** {baseline_label}  ")
    out.append(f"**Candidate:** {candidate_label}  ")
    out.append(f"**Baseline survivors:** {baseline.survivors_total}  ")
    out.append(f"**Candidate survivors:** {candidate.survivors_total} "
               f"(Δ: {candidate.survivors_total - baseline.survivors_total:+d})\n")

    levels = sorted(set(lvl.level for lvl in baseline.levels)
                    | set(lvl.level for lvl in candidate.levels))

    for level in levels:
        b = baseline.get_level(level)
        c = candidate.get_level(level)
        if b is None or c is None:
            out.append(f"### Pyramid Level {level}: not present in both logs\n")
            continue

        rec_marker = (" **(recommended)**"
                      if level == candidate.recommended_level else "")
        out.append(f"### Pyramid Level {level} ({c.description}){rec_marker}\n")
        out.append("| Metric | Baseline | Candidate | Δ | Direction |")
        out.append("|---|---|---|---|---|")

        rows = [
            ("Trades", b.trades, c.trades,
             f"{c.trades - b.trades:+d}", "informational"),
            ("Annualized GM LB (Regular)",
             f"{b.annualized_lb_regular_pct:.2f}%",
             f"{c.annualized_lb_regular_pct:.2f}%",
             f"{c.annualized_lb_regular_pct - b.annualized_lb_regular_pct:+.2f}pp",
             classify(c.annualized_lb_regular_pct - b.annualized_lb_regular_pct,
                      higher_is_better=True)),
            ("Annualized LB (MetaSel)",
             f"{b.annualized_lb_metasel_pct:.2f}%",
             f"{c.annualized_lb_metasel_pct:.2f}%",
             f"{c.annualized_lb_metasel_pct - b.annualized_lb_metasel_pct:+.2f}pp",
             classify(c.annualized_lb_metasel_pct - b.annualized_lb_metasel_pct,
                      higher_is_better=True)),
            ("Drawdown UB",
             f"{b.drawdown_ub_pct:.2f}%",
             f"{c.drawdown_ub_pct:.2f}%",
             f"{c.drawdown_ub_pct - b.drawdown_ub_pct:+.2f}pp",
             classify(c.drawdown_ub_pct - b.drawdown_ub_pct,
                      higher_is_better=False)),
            ("Loss streak UB", b.loss_streak_ub, c.loss_streak_ub,
             f"{c.loss_streak_ub - b.loss_streak_ub:+d}",
             classify(c.loss_streak_ub - b.loss_streak_ub,
                      higher_is_better=False)),
            ("Future month bound",
             f"{b.future_month_bound_pct:.2f}%",
             f"{c.future_month_bound_pct:.2f}%",
             f"{c.future_month_bound_pct - b.future_month_bound_pct:+.2f}pp",
             classify(c.future_month_bound_pct - b.future_month_bound_pct,
                      higher_is_better=True)),  # less negative is better
            ("MAR ratio",
             f"{b.mar_ratio:.2f}",
             f"{c.mar_ratio:.2f}",
             f"{c.mar_ratio - b.mar_ratio:+.2f}",
             classify(c.mar_ratio - b.mar_ratio,
                      higher_is_better=True)),
        ]
        for label, bv, cv, delta, direction in rows:
            out.append(f"| {label} | {bv} | {cv} | {delta} | {direction} |")
        out.append("")

    return "\n".join(out)


def classify(delta: float, higher_is_better: bool) -> str:
    """Label a metric direction as better/worse/same based on delta."""
    if abs(delta) < 1e-6:
        return "same"
    is_improvement = (delta > 0) if higher_is_better else (delta < 0)
    return "better" if is_improvement else "worse"


def render_verdict_section(
    baseline: ValidationLog,
    candidate: ValidationLog,
    decision: DecisionRuleResult,
    rule_params: dict,
) -> str:
    """Render the verdict and decision-rule application as markdown."""
    out = []
    out.append("## Verdict\n")

    if decision.verdict == "ADOPT":
        out.append("### Verdict: **ADOPT** the candidate HP configuration.\n")
        out.append("All three decision criteria are satisfied at the "
                   f"candidate's recommended pyramid level "
                   f"({candidate.recommended_level}).\n")
    elif decision.verdict == "DO NOT ADOPT":
        out.append("### Verdict: **DO NOT ADOPT** the candidate HP "
                   "configuration.\n")
        out.append("At least one decision criterion failed. The current "
                   "baseline configuration remains the deployment "
                   "recommendation for this ticker.\n")
    else:
        out.append(f"### Verdict: **{decision.verdict}**\n")

    out.append("**Decision criteria evaluation:**\n")
    for line in decision.rationale:
        marker = "[x]" if line.startswith("PASS") else "[ ]"
        out.append(f"- {marker} {line}")
    out.append("")

    out.append("**Decision rule parameters:**\n")
    for k, v in rule_params.items():
        out.append(f"- `{k}`: {v}")
    out.append("")

    return "\n".join(out)


def render_full_report(
    baseline: ValidationLog,
    candidate: ValidationLog,
    decision: DecisionRuleResult,
    ticker: str,
    baseline_label: str,
    candidate_label: str,
    rule_params: dict,
) -> str:
    """Render the full markdown report."""
    out = []
    out.append(f"# HP Comparison Report: {ticker}")
    out.append(f"\nGenerated: {datetime.now().strftime('%Y-%m-%d %H:%M:%S')}\n")

    # Summary line at the top
    out.append("## Summary\n")
    out.append(f"| Configuration | Verdict |")
    out.append(f"|---|---|")
    out.append(f"| {baseline_label} → {candidate_label} | "
               f"**{decision.verdict}** |")
    out.append("")

    # Side-by-side comparison
    out.append(render_comparison_table(baseline, candidate,
                                        baseline_label, candidate_label))

    # Verdict section
    out.append(render_verdict_section(baseline, candidate, decision,
                                       rule_params))

    # Methodology
    out.append("## Methodology\n")
    out.append("This report compares two validation pipeline runs for the "
               f"same ticker ({ticker}) at different holding period (HP) "
               "configurations. The baseline configuration is typically "
               "HP=8/8 (the production default); the candidate is the "
               "configuration suggested by `palholdinganalysis` or another "
               "analysis tool.\n")
    out.append("The decision rule used is the **refined Option B (primary "
               "metric rule)**: ADOPT if (1) MetaSel LB at the candidate's "
               "recommended pyramid level improves by at least "
               f"{rule_params.get('metasel_improvement_pp', '?')} percentage "
               "points, AND (2) no other pyramid level shows MetaSel "
               "degradation greater than "
               f"{rule_params.get('max_other_level_degradation_pp', '?')} "
               "percentage points, AND (3) drawdown UB at the recommended "
               "level does not worsen by more than "
               f"{rule_params.get('max_drawdown_worsening_pp', '?')} "
               "percentage points.\n")
    out.append("MetaSel is used as the primary metric because it accounts "
               "for selection bias inherent in pattern-mined strategies. "
               "The Regular bootstrap can show apparent improvements that "
               "shrink or disappear under proper selection accounting; "
               "MetaSel is the more conservative and deployment-relevant "
               "estimate.\n")

    return "\n".join(out) + "\n"


# ===========================================================================
# Roll-up CSV
# ===========================================================================

CSV_FIELDNAMES = [
    "timestamp",
    "ticker",
    "baseline_label",
    "candidate_label",
    "verdict",
    "baseline_survivors",
    "candidate_survivors",
    "survivors_delta",
    "recommended_level",
    "metasel_lb_baseline_pct",
    "metasel_lb_candidate_pct",
    "metasel_lb_delta_pp",
    "regular_lb_baseline_pct",
    "regular_lb_candidate_pct",
    "regular_lb_delta_pp",
    "drawdown_ub_baseline_pct",
    "drawdown_ub_candidate_pct",
    "drawdown_ub_delta_pp",
    "mar_baseline",
    "mar_candidate",
    "mar_delta",
]


def append_to_rollup_csv(
    csv_path: Path,
    ticker: str,
    baseline_label: str,
    candidate_label: str,
    baseline: ValidationLog,
    candidate: ValidationLog,
    decision: DecisionRuleResult,
) -> None:
    """Append one row per comparison to a roll-up CSV. Auto-creates header."""
    rec_level = candidate.recommended_level
    base_rec = baseline.get_level(rec_level) if rec_level >= 0 else None
    cand_rec = candidate.get_level(rec_level) if rec_level >= 0 else None

    def get(obj, attr, default=0.0):
        return getattr(obj, attr, default) if obj is not None else default

    row = {
        "timestamp": datetime.now().isoformat(timespec="seconds"),
        "ticker": ticker,
        "baseline_label": baseline_label,
        "candidate_label": candidate_label,
        "verdict": decision.verdict,
        "baseline_survivors": baseline.survivors_total,
        "candidate_survivors": candidate.survivors_total,
        "survivors_delta": candidate.survivors_total - baseline.survivors_total,
        "recommended_level": rec_level,
        "metasel_lb_baseline_pct": f"{get(base_rec, 'annualized_lb_metasel_pct'):.4f}",
        "metasel_lb_candidate_pct": f"{get(cand_rec, 'annualized_lb_metasel_pct'):.4f}",
        "metasel_lb_delta_pp": (
            f"{get(cand_rec, 'annualized_lb_metasel_pct') - get(base_rec, 'annualized_lb_metasel_pct'):.4f}"
        ),
        "regular_lb_baseline_pct": f"{get(base_rec, 'annualized_lb_regular_pct'):.4f}",
        "regular_lb_candidate_pct": f"{get(cand_rec, 'annualized_lb_regular_pct'):.4f}",
        "regular_lb_delta_pp": (
            f"{get(cand_rec, 'annualized_lb_regular_pct') - get(base_rec, 'annualized_lb_regular_pct'):.4f}"
        ),
        "drawdown_ub_baseline_pct": f"{get(base_rec, 'drawdown_ub_pct'):.4f}",
        "drawdown_ub_candidate_pct": f"{get(cand_rec, 'drawdown_ub_pct'):.4f}",
        "drawdown_ub_delta_pp": (
            f"{get(cand_rec, 'drawdown_ub_pct') - get(base_rec, 'drawdown_ub_pct'):.4f}"
        ),
        "mar_baseline": f"{get(base_rec, 'mar_ratio'):.4f}",
        "mar_candidate": f"{get(cand_rec, 'mar_ratio'):.4f}",
        "mar_delta": (
            f"{get(cand_rec, 'mar_ratio') - get(base_rec, 'mar_ratio'):.4f}"
        ),
    }

    write_header = not csv_path.exists()
    with open(csv_path, "a", newline="") as f:
        w = csv.DictWriter(f, fieldnames=CSV_FIELDNAMES)
        if write_header:
            w.writeheader()
        w.writerow(row)


# ===========================================================================
# Main
# ===========================================================================

def main():
    parser = argparse.ArgumentParser(
        description="Compare two validation pipeline log files and produce "
                    "an HP-change adoption verdict.",
    )
    parser.add_argument("--ticker", required=True,
                        help="Ticker symbol (e.g., FXI)")
    parser.add_argument("--baseline-log", type=Path, required=True,
                        help="Path to the baseline validation log")
    parser.add_argument("--candidate-log", type=Path, required=True,
                        help="Path to the candidate validation log")
    parser.add_argument("--baseline-hp-long", type=int, default=8,
                        help="Long-side HP in baseline (for labeling). "
                             "Default: 8")
    parser.add_argument("--baseline-hp-short", type=int, default=8,
                        help="Short-side HP in baseline. Default: 8")
    parser.add_argument("--candidate-hp-long", type=int, required=True,
                        help="Long-side HP in candidate")
    parser.add_argument("--candidate-hp-short", type=int, required=True,
                        help="Short-side HP in candidate")
    parser.add_argument("--metasel-improvement-pp", type=float, default=2.0,
                        help="MetaSel LB improvement threshold at the "
                             "recommended level (in pp). Default: 2.0")
    parser.add_argument("--max-other-level-degradation-pp", type=float,
                        default=1.0,
                        help="Max allowed MetaSel degradation at any "
                             "non-recommended level (in pp). Default: 1.0")
    parser.add_argument("--max-drawdown-worsening-pp", type=float,
                        default=0.5,
                        help="Max allowed drawdown UB worsening at the "
                             "recommended level (in pp). Default: 0.5")
    parser.add_argument("--output", type=Path,
                        help="Output report path. Default: "
                             "<ticker>_hp_comparison_<timestamp>.md")
    parser.add_argument("--output-csv", type=Path,
                        help="Optional roll-up CSV path. One row per "
                             "comparison appended (auto-creates header).")
    parser.add_argument("--quiet", action="store_true",
                        help="Suppress detailed stdout; only print verdict.")

    args = parser.parse_args()

    # Validate inputs
    for log_path in (args.baseline_log, args.candidate_log):
        if not log_path.exists():
            print(f"Error: log file not found: {log_path}", file=sys.stderr)
            return 1

    # Parse logs
    if not args.quiet:
        print(f"Parsing {args.baseline_log}...")
    baseline = parse_validation_log(args.baseline_log)
    if not baseline.levels:
        print(f"Error: no pyramid levels parsed from {args.baseline_log}",
              file=sys.stderr)
        return 1

    if not args.quiet:
        print(f"Parsing {args.candidate_log}...")
    candidate = parse_validation_log(args.candidate_log)
    if not candidate.levels:
        print(f"Error: no pyramid levels parsed from {args.candidate_log}",
              file=sys.stderr)
        return 1

    # Build labels
    baseline_label = (
        f"HP={args.baseline_hp_long}/{args.baseline_hp_short}"
    )
    candidate_label = (
        f"HP={args.candidate_hp_long}/{args.candidate_hp_short}"
    )

    if not args.quiet:
        print(f"\nBaseline: {baseline_label} "
              f"({baseline.survivors_total} survivors, "
              f"{len(baseline.levels)} pyramid levels parsed)")
        print(f"Candidate: {candidate_label} "
              f"({candidate.survivors_total} survivors, "
              f"{len(candidate.levels)} pyramid levels parsed)")
        print(f"Recommended pyramid level: {candidate.recommended_level}")

    # Apply decision rule
    rule_params = {
        "metasel_improvement_pp": args.metasel_improvement_pp,
        "max_other_level_degradation_pp": args.max_other_level_degradation_pp,
        "max_drawdown_worsening_pp": args.max_drawdown_worsening_pp,
    }

    decision = apply_decision_rule(
        baseline,
        candidate,
        metasel_improvement_pp=args.metasel_improvement_pp,
        max_other_level_degradation_pp=args.max_other_level_degradation_pp,
        max_drawdown_worsening_pp=args.max_drawdown_worsening_pp,
    )

    # Render report
    report_text = render_full_report(
        baseline, candidate, decision,
        ticker=args.ticker,
        baseline_label=baseline_label,
        candidate_label=candidate_label,
        rule_params=rule_params,
    )

    # Write report
    if args.output:
        output_path = args.output
    else:
        ts = datetime.now().strftime("%Y%m%d_%H%M%S")
        output_path = Path(f"{args.ticker}_hp_comparison_{ts}.md")

    output_path.write_text(report_text)

    # Append to roll-up CSV if requested
    if args.output_csv:
        append_to_rollup_csv(
            args.output_csv,
            ticker=args.ticker,
            baseline_label=baseline_label,
            candidate_label=candidate_label,
            baseline=baseline,
            candidate=candidate,
            decision=decision,
        )

    # Print verdict and key info to stdout
    print(f"\n{'='*60}")
    print(f"Ticker:    {args.ticker}")
    print(f"Baseline:  {baseline_label}")
    print(f"Candidate: {candidate_label}")
    print(f"Verdict:   {decision.verdict}")
    print(f"{'='*60}")
    if not args.quiet:
        for line in decision.rationale:
            marker = "  ✓" if line.startswith("PASS") else "  ✗"
            print(f"{marker} {line}")
        print(f"\nReport written to: {output_path}")
        if args.output_csv:
            print(f"Roll-up appended to: {args.output_csv}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
