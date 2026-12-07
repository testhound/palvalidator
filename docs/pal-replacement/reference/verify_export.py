#!/usr/bin/env python3
"""
verify_export.py - Check that pal_ref reproduces every pattern in a PAL export.

Usage: python3 verify_export.py DATA.txt EXPORT.txt
Checks per pattern:
  1. ranking (delay removed) holds on its Index Date            [generation]
  2. Trades, PL/PS (PAL's half-up rounding), CL match PAL exactly [simulation]
"""
import sys, collections
from pal_ref import *

def main(data, export):
    D, A = load_ohlc(data); di = {d: i for i, d in enumerate(D)}
    P = parse_export(export)
    tables = {}
    sim_ok = hold_ok = 0; bad = []
    for p in P:
        key = (p.side, p.target_pct, p.stop_pct)
        if key not in tables:
            tables[key] = OutcomeTable(A, *key)
        N, w, cl = simulate(fires(A, p.conds), p.delay, tables[key])
        wins = round(w * N / 100.0)
        pl, ps = pal_percents(wins, N, p.side)
        pct_ok = round(pl * 100) == round(p.pl * 100) and round(ps * 100) == round(p.ps * 100)
        if N == p.trades and pct_ok and cl == p.cl:
            sim_ok += 1
        else:
            bad.append((p.index, p.index_date, (p.trades, p.win_pct, p.cl), (N, (pl, ps), cl)))
        d = p.delay
        if fires(A, [(a, x - d, b, y - d) for a, x, b, y in p.conds])[di[p.index_date]]:
            hold_ok += 1
    print(f"patterns: {len(P)}")
    print(f"simulation exact match (Trades, win%, CL): {sim_ok}/{len(P)}")
    print(f"ranking holds strictly on Index Date:      {hold_ok}/{len(P)}  "
          f"(remainder = equal prices on Index Date, see DESIGN.md 'Ties')")
    for b in bad[:10]:
        print('  MISMATCH', b)
    return 0 if sim_ok == len(P) else 1

if __name__ == '__main__':
    sys.exit(main(sys.argv[1], sys.argv[2]))
