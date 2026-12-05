#!/usr/bin/env python3
"""
regen.py - Run the reference generator and compare with a PAL export.

Usage:
  python3 regen.py DATA EXPORT CATALOG SIDE TARGET STOP [options]
Options:
  --min-trades N     (default 9)       --max-cl N        (default 4)
  --pf X             (default 2.0)     --window N        (default 500)
  --max-delay N      (default 5)       --out FILE        (write PAL-format output)
  --window 0 searches candidates from the entire in-sample history
  --modes M[,M...]   restrict the catalog (and the PAL comparison) to these search modes:
                     Close, HighLow, Mixed, OpenClose (default: all)
"""
import sys, os, argparse, collections, time
from pal_ref import *
from build_catalog import load_catalog

def key_of(p):
    return (p.side, tuple(p.conds))

def undelayed(p):
    d = p.delay
    return (p.side, tuple((a, x - d, b, y - d) for a, x, b, y in p.conds))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('data'); ap.add_argument('export'); ap.add_argument('catalog')
    ap.add_argument('side', choices=['L', 'S']); ap.add_argument('target', type=float); ap.add_argument('stop', type=float)
    ap.add_argument('--min-trades', type=int, default=9); ap.add_argument('--max-cl', type=int, default=4)
    ap.add_argument('--pf', type=float, default=2.0); ap.add_argument('--window', type=int, default=500, help='bars; 0 = entire in-sample history')
    ap.add_argument('--max-delay', type=int, default=5); ap.add_argument('--out')
    ap.add_argument('--modes', help='comma-separated search modes (default: all)')
    a = ap.parse_args()
    D, A = load_ohlc(a.data)
    cat = load_catalog(a.catalog)
    modes = set(a.modes.split(',')) if a.modes else None
    if modes:
        unknown = modes - {'Close', 'HighLow', 'Mixed', 'OpenClose'}
        if unknown:
            ap.error(f"unknown search mode(s): {', '.join(sorted(unknown))}")
        cat = [c for c in cat if c[0] in modes]
    t0 = time.time()
    gen, tested, eligible = generate(A, D, cat, a.side, a.target, a.stop, window=a.window,
                           max_delay=a.max_delay, min_trades=a.min_trades, max_cl=a.max_cl, pf=a.pf,
                           source_file=os.path.basename(a.data))
    print(f"generated {len(gen)} patterns from {tested} (ranking, delay) hypotheses "
          f"({eligible} with >= {a.min_trades} occurrences) in {time.time()-t0:.1f}s")
    pal = [p for p in parse_export(a.export)
           if p.side == a.side and p.target_pct == a.target and p.stop_pct == a.stop
           and (modes is None or p.mode in modes)]
    g_exact = {key_of(p): p for p in gen}
    g_rank = {undelayed(p): p for p in gen}
    rank = sum(undelayed(p) in g_rank for p in pal)
    exact = sum(key_of(p) in g_exact for p in pal)
    stats_ok = sum(1 for p in pal if key_of(p) in g_exact and
                   (g_exact[key_of(p)].trades, g_exact[key_of(p)].cl) == (p.trades, p.cl))
    date_ok = sum(1 for p in pal if key_of(p) in g_exact and g_exact[key_of(p)].index_date == p.index_date)
    pal_rank = {undelayed(p) for p in pal}
    extra = [p for p in gen if undelayed(p) not in pal_rank]
    pct = lambda x, y: f"{100*x/y:.1f}%" if y else "n/a"
    print(f"PAL patterns: {len(pal)}")
    print(f"  same ranking found by generator:   {rank} ({pct(rank, len(pal))})")
    print(f"  same ranking AND same delay:       {exact} ({pct(exact, len(pal))})  "
          f"[stats equal: {stats_ok}, Index Date equal: {date_ok}]")
    print(f"generator patterns not in PAL export: {len(extra)} ({pct(len(extra), len(gen))} of generated)")
    missing = [p for p in pal if undelayed(p) not in g_rank]
    print('  missing by mode:', collections.Counter(p.mode for p in missing).most_common())
    print('  extra by mode:  ', collections.Counter(p.mode for p in extra).most_common())
    if a.out:
        with open(a.out, 'w') as f:
            f.write("Code For Selected Patterns\n" + '-' * 130 + "\n \n")
            for p in gen:
                f.write(format_pattern(p) + "\n \n")

if __name__ == '__main__':
    main()
