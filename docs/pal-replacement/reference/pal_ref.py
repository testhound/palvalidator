"""
pal_ref.py - Reference implementation of Price Action Lab (PAL) behaviour,
reverse-engineered and verified against a 12,060-pattern DIA export.

Contents
  load_ohlc(path)            -> dates, ndarray [n,4] (O,H,L,C)
  parse_export(path)         -> list[Pattern]
  format_pattern(p)          -> PAL export text block
  fires(A, conds)            -> bool ndarray: pattern holds at bar t (strict >)
  simulate(A, p, fz)         -> (trades, win_pct, max_consecutive_losses)
  Pattern helpers: delay, template shape, family
"""
import re
from decimal import Decimal
import numpy as np
from dataclasses import dataclass, field

FIELDS = {'OPEN': 0, 'HIGH': 1, 'LOW': 2, 'CLOSE': 3}
FNAME = ['OPEN', 'HIGH', 'LOW', 'CLOSE']
FCHAR = 'OHLC'

# ---------------------------------------------------------------- data

def load_ohlc(path):
    """PAL input format: date(YYYYMMDD),open,high,low,close  (no header)."""
    dates, rows = [], []
    for line in open(path):
        p = line.strip().split(',')
        if len(p) >= 5:
            dates.append(p[0])
            rows.append([float(x) for x in p[1:5]])
    return dates, np.array(rows)

# ---------------------------------------------------------------- patterns

@dataclass
class Pattern:
    index: int            # PAL template Index
    index_date: str       # YYYYMMDD bar the ranking was read from
    pl: float             # % long winners
    ps: float             # % short winners (= 100 - pl)
    trades: int
    cl: int               # max consecutive losers
    side: str             # 'L' or 'S'
    target_pct: float
    stop_pct: float
    conds: list = field(default_factory=list)  # [(f1,o1,f2,o2)] meaning F1[o1] > F2[o2]
    source_file: str = 'DIA_IS.txt'

    @property
    def points(self):
        """Ordered chain of (field, offset), highest first."""
        pts = [(self.conds[0][0], self.conds[0][1])]
        for f1, o1, f2, o2 in self.conds:
            pts.append((f2, o2))
        return pts

    @property
    def delay(self):
        return min(o for _, o in self.points)

    @property
    def shape(self):
        """Template: sorted (field, offset-delay) points, ranking removed."""
        d = self.delay
        return tuple(sorted((f, o - d) for f, o in self.points))

    @property
    def family(self):
        """Search-mode family: fields used + per-bar field combinations."""
        bars = {}
        for f, o in self.shape:
            bars.setdefault(o, '')
            bars[o] += FCHAR[f]
        fields = ''.join(c for c in FCHAR if any(FCHAR[f] == c for f, _ in self.shape))
        combos = '/'.join(sorted(set(bars.values())))
        return f"{fields}:{combos}"

    @property
    def mode(self):
        """
        PAL 'Deep' search mode the template belongs to. The Index is unique within
        a mode (verified on DIA and UNG): Close (67 groups), HighLow (153),
        OpenClose (153), Mixed (172) -- 545 templates in total (PAL manual).
        """
        f = self.family
        if f == 'C:C':
            return 'Close'
        if f == 'HL:HL':
            return 'HighLow'
        if f == 'OC:OC':
            return 'OpenClose'
        return 'Mixed'

    @property
    def win_pct(self):
        return self.pl if self.side == 'L' else self.ps

    def is_chain(self):
        for i in range(1, len(self.conds)):
            if (self.conds[i][0], self.conds[i][1]) != (self.conds[i-1][2], self.conds[i-1][3]):
                return False
        return True

_HDR = re.compile(r'\{File:(\S+)\s+Index:(\d+)\s+Index Date:(\d+)\s+PL:([\d.]+)%\s+'
                  r'PS:([\d.]+)%\s+Trades:(\d+)\s+CL:(\d+)\}')
_COND = re.compile(r'(OPEN|HIGH|LOW|CLOSE) OF (\d+) (?:BARS|DAYS) AGO > '
                   r'(OPEN|HIGH|LOW|CLOSE) OF (\d+) (?:BARS|DAYS) AGO')
_PCT = re.compile(r'ENTRY PRICE [+-] ([\d.]+) %')

def parse_export(path):
    """Parse a PAL 'Code For Selected Patterns' export. Accepts BARS/DAYS AGO."""
    out = []
    for block in open(path).read().split('-----'):
        h = _HDR.search(block)
        if not h or 'IF ' not in block:
            continue
        conds = [(FIELDS[a], int(x), FIELDS[b], int(y))
                 for a, x, b, y in _COND.findall(block)]
        pct = [float(v) for v in _PCT.findall(block)]
        out.append(Pattern(index=int(h.group(2)), index_date=h.group(3),
                           pl=float(h.group(4)), ps=float(h.group(5)),
                           trades=int(h.group(6)), cl=int(h.group(7)),
                           side='L' if 'THEN BUY' in block else 'S',
                           target_pct=pct[0], stop_pct=pct[1],
                           conds=conds, source_file=h.group(1)))
    return out

def _fmt_pct_value(x):
    """
    Target/stop percentage exactly as supplied, without trailing zeros or a bare
    point, and never in exponent form: 1.08202 -> '1.08202', 2.5 -> '2.5',
    3.0 -> '3', 1e-05 -> '0.00001'. (repr() gives the shortest text that reads
    back as the same float, i.e. the value as supplied.)
    """
    s = format(Decimal(repr(float(x))), 'f')
    if '.' in s:
        s = s.rstrip('0').rstrip('.')
    return s

def _fmt_trim(x):
    """PAL prints the opposite side's percentage with trailing zeros removed."""
    s = f"{x:.2f}".rstrip('0').rstrip('.')
    return s

def format_pattern(p):
    """
    Emit a PAL export block. Format details reproduced from PAL:
      * the traded side's percentage is printed with 2 decimals, the other side
        with trailing zeros trimmed (e.g. 'PL:76.00%  PS:24%')
      * conditions always use 'BARS AGO' (PAL sometimes writes 'DAYS AGO' for
        the right-hand operand; parsers must accept both)
      * target/stop percentages are printed exactly as supplied by palsetup,
        without trailing zeros (a whole number has no '.0')
    """
    if p.side == 'L':
        pl, ps = f"{p.pl:.2f}", _fmt_trim(p.ps)
    else:
        pl, ps = _fmt_trim(p.pl), f"{p.ps:.2f}"
    lines = [f"{{File:{p.source_file}  Index:{p.index}  Index Date:{p.index_date}  "
             f"PL:{pl}%  PS:{ps}%  Trades:{p.trades}  CL:{p.cl}}}", ""]
    for i, (f1, o1, f2, o2) in enumerate(p.conds):
        kw = 'IF' if i == 0 else 'AND'
        lines.append(f"{kw} {FNAME[f1]} OF {o1} BARS AGO > {FNAME[f2]} OF {o2} BARS AGO")
    if p.side == 'L':
        lines += ["THEN BUY NEXT BAR ON THE OPEN WITH",
                  f"PROFIT TARGET AT ENTRY PRICE + {_fmt_pct_value(p.target_pct)} %",
                  f"AND STOP LOSS AT ENTRY PRICE - {_fmt_pct_value(p.stop_pct)} %"]
    else:
        lines += ["THEN SELL NEXT BAR ON THE OPEN WITH",
                  f"PROFIT TARGET AT ENTRY PRICE - {_fmt_pct_value(p.target_pct)} %",
                  f"AND STOP LOSS AT ENTRY PRICE + {_fmt_pct_value(p.stop_pct)} %"]
    lines.append('-' * 130)
    return '\n'.join(lines)

# ---------------------------------------------------------------- evaluation

def fires(A, conds):
    """Boolean array: all conditions F1[t-o1] > F2[t-o2] hold at bar t (STRICT >)."""
    n = len(A)
    m = np.ones(n, bool)
    mx = max(max(c[1], c[3]) for c in conds)
    m[:mx] = False
    for f1, o1, f2, o2 in conds:
        a = np.full(n, -np.inf); b = np.full(n, np.inf)
        a[o1:] = A[:n - o1, f1]
        b[o2:] = A[:n - o2, f2]
        m &= a > b
    return m

class OutcomeTable:
    """
    Precomputed trade outcome for a signal at bar t (entry at open of t+1),
    for one (side, target%, stop%). out[t] in {1 win, 0 loss, -1 unresolved},
    ex[t] = exit bar index.

    PAL rules (verified 12,060/12,060):
      * entry = Open[t+1]
      * target/stop = entry * (1 +/- pct/100)
      * exits are checked from the ENTRY bar onward using that bar's High/Low
      * if target and stop are both touched on the same bar -> LOSS
      * trades unresolved at end of data are not counted
    """
    def __init__(self, A, side, target_pct, stop_pct):
        n = len(A)
        self.out = np.full(n, -1, dtype=np.int8)
        self.ex = np.full(n, n, dtype=np.int64)
        long = side == 'L'
        for t in range(n - 1):
            e = A[t + 1, 0]
            if long:
                tp, sp = e * (1 + target_pct / 100), e * (1 - stop_pct / 100)
            else:
                tp, sp = e * (1 - target_pct / 100), e * (1 + stop_pct / 100)
            for k in range(t + 1, n):
                _, H, L, _ = A[k]
                hit_s = L <= sp if long else H >= sp
                hit_t = H >= tp if long else L <= tp
                if hit_s:
                    self.out[t] = 0; self.ex[t] = k; break
                if hit_t:
                    self.out[t] = 1; self.ex[t] = k; break

def simulate(fz, delay, table):
    """
    One position at a time. A signal at bar t is taken only if the
    UNDELAYED pattern formation bar (t - delay) is >= the previous trade's
    exit bar. (For delay 0 a signal on the exit bar itself is allowed.)
    Returns (trades, win_pct, max_consecutive_losses).
    """
    busy = -10**9
    res = []
    for t in np.nonzero(fz)[0]:
        if t - delay < busy or table.out[t] < 0:
            continue
        res.append(int(table.out[t]))
        busy = int(table.ex[t])
    n = len(res); w = sum(res)
    cl = run = 0
    for r in res:
        run = run + 1 if r == 0 else 0
        cl = max(cl, run)
    return n, (100.0 * w / n if n else 0.0), cl

def pal_win_hundredths(wins, trades):
    """
    Win percentage in hundredths of a percent, rounded as PAL prints it: exact halves
    round UP (25/32 = 78.125% -> 7813 -> "78.13"). Python's round() and '%.2f' round
    that tie down (78.12), so they must not be used. Exact integer arithmetic.
    """
    if trades == 0:
        return 0
    return (20000 * wins + trades) // (2 * trades)

def pal_percents(wins, trades, side):
    """
    (PL, PS) as PAL prints them: the traded side rounded half up, the other side
    100 minus that ROUNDED value (25/32 long -> PL 78.13, PS 21.87).
    """
    h = pal_win_hundredths(wins, trades)
    traded, other = h / 100.0, (10000 - h) / 100.0
    return (traded, other) if side == 'L' else (other, traded)

def min_profitability(target_pct, stop_pct, pf=2.0):
    """PAL acceptance threshold (Harris profitability rule, alpha=1): P >= Pf/(Pf + T/S)."""
    return 100.0 * pf / (pf + target_pct / stop_pct)

# ---------------------------------------------------------------- generation

def ranking_signatures(A, shape):
    """
    For a template (list of (field, offset) points, offsets >= 0), compute at every
    bar t the strict ranking of the points' prices.

    Returns (sig, valid):
      sig[t]   : tuple of point indices ordered highest -> lowest (as bytes key)
      valid[t] : False if t < max offset or any two points are equal (a strict
                 '>' chain cannot hold on that bar)
    Two bars with the same signature satisfy exactly the same chain pattern, so one
    pass gives every pattern the template can produce and every bar it fires on.
    """
    n = len(A)
    k = len(shape)
    mx = max(o for _, o in shape)
    M = np.full((n, k), np.nan)
    for j, (f, o) in enumerate(shape):
        M[o:, j] = A[:n - o, f]
    valid = np.ones(n, bool)
    valid[:mx] = False
    order = np.argsort(-M, axis=1, kind='stable')          # highest first
    srt = np.take_along_axis(M, order, axis=1)
    valid &= np.all(srt[:, :-1] > srt[:, 1:], axis=1)       # strict: no ties
    keys = [order[t].astype(np.int8).tobytes() for t in range(n)]
    return keys, valid, order

def chain_from_order(shape, order_row, delay):
    """Chain conditions (highest first) for a ranking, with offsets shifted by delay."""
    pts = [shape[j] for j in order_row]
    return [(pts[i][0], pts[i][1] + delay, pts[i + 1][0], pts[i + 1][1] + delay)
            for i in range(len(pts) - 1)]

def choose_delay(stats, threshold, min_trades, max_cl):
    """
    Delay selection hypothesis (matches 95% of DIA export): scan delays in
    increasing order; keep the first delay that passes the filters; replace it
    only with a later delay whose win% is STRICTLY higher. Returns index or None.
    """
    best = None
    for d, (N, w, cl) in enumerate(stats):
        ok = N >= min_trades and cl <= max_cl and w >= threshold - 1e-9
        if ok and (best is None or w > stats[best][1] + 1e-9):
            best = d
    return best

def generate(A, dates, catalog, side, target_pct, stop_pct,
             window=500, max_delay=5, min_trades=9, max_cl=4, pf=2.0, source_file='DIA_IS.txt'):
    """
    Reference PAL search for one side.

    catalog : iterable of (mode, index, shape) with shape = tuple of (field, offset);
              templates sharing a shape report the lowest Index (PAL behaviour)
    window  : rankings are read only from the last `window` bars (PAL Index Dates);
              window=None or 0 uses the entire in-sample history
    source_file : the export's "File:" field (the in-sample data file name)
    Returns (patterns, tested, eligible):
      patterns : one Pattern per distinct ranking that passes
      tested   : number of (ranking, delay) hypotheses evaluated
      eligible : hypotheses with at least `min_trades` occurrences, i.e. ones that
                 could possibly pass (a fairer multiple-testing count)
    """
    n = len(A)
    table = OutcomeTable(A, side, target_pct, stop_pct)
    thr = min_profitability(target_pct, stop_pct, pf)
    w0 = 0 if not window else max(0, n - window)
    out, tested, eligible = [], 0, 0
    emitted = set()   # rankings already evaluated (shared shapes: counted once, lowest Index wins)
    for family, index, shape in sorted(catalog, key=lambda c: (c[0], c[1])):
        keys, valid, order = ranking_signatures(A, list(shape))
        # bars per signature (only strict, tie-free bars can fire)
        bars = {}
        for t in np.nonzero(valid)[0]:
            bars.setdefault(keys[t], []).append(t)
        # signatures present in the Index-Date window; latest occurrence = Index Date
        latest = {}
        for t in range(w0, n):
            if valid[t]:
                latest[keys[t]] = t
        for key, t_idx in latest.items():
            rank_id = tuple(chain_from_order(shape, order[t_idx], 0))
            if rank_id in emitted:
                continue
            emitted.add(rank_id)       # evaluated once, whether or not it passes
            fb = np.array(bars[key])
            stats = []
            for d in range(max_delay + 1):
                fz = np.zeros(n, bool)
                sb = fb + d
                fz[sb[sb < n]] = True
                stats.append(simulate(fz, d, table))
                tested += 1
                if int((sb < n).sum()) >= min_trades:
                    eligible += 1
            d = choose_delay(stats, thr, min_trades, max_cl)
            if d is None:
                continue
            N, w, cl = stats[d]
            wins = round(w * N / 100.0)
            pl, ps = pal_percents(wins, N, side)
            out.append(Pattern(index=index, index_date=dates[t_idx],
                               pl=pl, ps=ps,
                               trades=N, cl=cl, side=side,
                               target_pct=target_pct, stop_pct=stop_pct,
                               conds=chain_from_order(shape, order[t_idx], d),
                               source_file=source_file))
    # Deterministic total order: Index Date newest first, then template, then ranking
    out.sort(key=lambda p: (-int(p.index_date), p.family, p.index, p.conds))
    return out, tested, eligible
