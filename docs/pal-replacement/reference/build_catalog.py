#!/usr/bin/env python3
"""
build_catalog.py - Recover PAL's template catalog from PAL export files.

Usage:
  python3 build_catalog.py CATALOG.json EXPORT_OR_DIR [EXPORT_OR_DIR ...]
  python3 build_catalog.py --rebuild CATALOG.json EXPORT_OR_DIR [...]

Each argument after CATALOG.json may be an export file or a DIRECTORY. For a
directory, every *.txt file in it (not subdirectories) is read, in name order.
Files that contain no PAL patterns (for example price data files) are reported
and skipped, so a directory may hold other .txt files too:

  python3 build_catalog.py pal_template_catalog.json ~/pal_exports/

ADDITIVE BY DEFAULT: if CATALOG.json already exists, its templates are kept and the
new exports are merged into it. You only need to pass the NEW exports, e.g.

  python3 build_catalog.py pal_template_catalog.json QQQ_export.txt

An export whose file name is already recorded in the catalog is skipped, so running
the same file twice does not double-count it. --rebuild ignores any existing catalog
and builds from the listed files only.

A template is the set of (field, offset) points of a pattern after removing the
delay (smallest offset). PAL's 'Deep' search consists of four search modes, and the
Index identifies the template within its mode:
    Close 67, Mixed 172, HighLow 153, OpenClose 153  (= 545 templates, PAL manual)
PAL numbers templates in one of two ways, depending on how the search was run:
  per mode  : each mode counts from 1 (Close 1-67, Mixed 1-172, ...)
  global    : one sequence across all modes, Mixed 1-172, HighLow 173-325,
              OpenClose 326-478, Close 479-545
Both name the same 545 templates (verified: every global Index above its mode's
range has exactly the shape of the per-mode Index minus the offset). The catalog
stores the per-mode Index; global numbers are converted on reading, and an existing
catalog that holds global numbers is converted when it is loaded.
Within a mode each Index must map to exactly one shape. If any export contradicts
the catalog (same mode and Index, different shape), the catalog is NOT written and
the script exits with status 1, so a good catalog is never overwritten with a bad one.
"""
import glob, json, os, sys, collections
from pal_ref import parse_export, FCHAR

MODE_SIZES = {'Close': 67, 'Mixed': 172, 'HighLow': 153, 'OpenClose': 153}
# Start of each mode in PAL's global numbering (Mixed, HighLow, OpenClose, Close).
GLOBAL_OFFSET = {'Mixed': 0, 'HighLow': 172, 'OpenClose': 325, 'Close': 478}


def canonical_index(mode, index):
    """Per-mode Index for an Index in either numbering; None if out of both ranges."""
    size = MODE_SIZES[mode]
    if 1 <= index <= size:
        return index
    j = index - GLOBAL_OFFSET[mode]
    return j if 1 <= j <= size else None


def _load_existing(path, conflicts):
    """-> (cat, fam, seen, markets, sources) from an existing catalog file.
    Entries stored under a global Index are converted and merged into their
    per-mode entry; disagreements are appended to `conflicts`."""
    cat, fam, seen = {}, {}, collections.Counter()
    markets = collections.defaultdict(set)
    d = json.load(open(path))
    n_conv = 0
    for e in d['templates']:
        shape = tuple(sorted((FCHAR.index(f), o) for f, o in e['points']))
        idx = canonical_index(e['mode'], e['index'])
        if idx is None:
            conflicts.append((os.path.basename(path), (e['mode'], e['index']), 'Index out of range', shape))
            continue
        n_conv += idx != e['index']
        key = (e['mode'], idx)
        if key in cat and cat[key] != shape:
            conflicts.append((os.path.basename(path), key, cat[key], shape))
            continue
        cat[key] = shape
        fam[key] = e.get('family', '')
        seen[key] += e.get('patterns_seen', 0)
        markets[key].update(e.get('markets_seen', []))
    if n_conv:
        print(f"Converted {n_conv} catalog entries from global to per-mode Index numbering")
    return cat, fam, seen, markets, list(d.get('source_exports', []))


def _expand(args):
    """Expand directory arguments into their *.txt files (sorted, non-recursive)."""
    out = []
    for a in args:
        if os.path.isdir(a):
            files = sorted(f for f in glob.glob(os.path.join(a, '*.txt')) if os.path.isfile(f))
            print(f"Directory {a}: {len(files)} .txt files")
            out.extend(files)
        elif os.path.isfile(a):
            out.append(a)
        else:
            print(f"  warning: {a} not found, ignored")
    return out


def main(argv):
    rebuild = '--rebuild' in argv
    args = [a for a in argv if a != '--rebuild']
    if len(args) < 2:
        print(__doc__)
        return 2
    out_path, paths = args[0], _expand(args[1:])
    if not paths:
        print("No export files to read.")
        return 2

    conflicts = []
    if os.path.exists(out_path) and not rebuild:
        cat, fam, seen, markets, sources = _load_existing(out_path, conflicts)
        print(f"Merging into existing catalog {out_path} ({len(cat)} templates, "
              f"{len(sources)} exports already included)")
    else:
        cat, fam, seen = {}, {}, collections.Counter()
        markets = collections.defaultdict(set)
        sources = []
        print(f"Building new catalog {out_path}")

    before = set(cat)
    already = {os.path.basename(s) for s in sources}
    for path in paths:
        name = os.path.basename(path)
        if name in already:
            print(f"  skip {name}: already included in the catalog")
            continue
        try:
            patterns = parse_export(path)
        except (UnicodeDecodeError, OSError) as e:
            print(f"  skip {name}: cannot read ({e.__class__.__name__})")
            continue
        if not patterns:
            print(f"  skip {name}: no PAL patterns found (not an export file?)")
            continue
        n_new = 0
        is_global = any(p.index > MODE_SIZES[p.mode] for p in patterns)
        for p in patterns:
            idx = canonical_index(p.mode, p.index)
            if idx is None:
                conflicts.append((name, (p.mode, p.index), 'Index out of range', p.shape))
                continue
            key = (p.mode, idx)
            if key in cat and cat[key] != p.shape:
                conflicts.append((name, key, cat[key], p.shape))
                continue
            if key not in cat:
                n_new += 1
            cat[key] = p.shape
            fam[key] = p.family
            seen[key] += 1
            markets[key].add(p.source_file)
        sources.append(path)
        already.add(name)
        note = '  (global Index numbering)' if is_global else ''
        print(f"  read {name}: {len(patterns)} patterns, {n_new} new templates{note}")

    added = sorted(set(cat) - before)
    print(f"{len(cat)} of {sum(MODE_SIZES.values())} templates "
          f"({len(added)} added this run); {len(conflicts)} conflicts")
    for m, size in MODE_SIZES.items():
        have = sorted(i for (mm, i) in cat if mm == m)
        missing = sorted(set(range(1, size + 1)) - set(have))
        shown = missing if len(missing) <= 40 else f"{len(missing)} indexes"
        print(f"  {m:10s} {len(have):3d}/{size}  missing Index: {shown}")
    if added and len(added) <= 40:
        print("  added:", ', '.join(f"{m} {i}" for m, i in added))

    if conflicts:
        for c in conflicts[:20]:
            print('CONFLICT', c)
        print(f"Catalog NOT written: {len(conflicts)} conflicts must be investigated first.")
        return 1

    entries = [{
        'mode': mode, 'index': idx, 'family': fam[(mode, idx)],
        'points': [[FCHAR[f], o] for f, o in shape],
        'n_points': len(shape), 'max_offset': max(o for _, o in shape),
        'patterns_seen': seen[(mode, idx)],
        'markets_seen': sorted(markets[(mode, idx)]),
    } for (mode, idx), shape in sorted(cat.items())]
    json.dump({'source_exports': sources, 'n_templates': len(entries),
               'expected_templates': MODE_SIZES, 'n_conflicts': 0,
               'index_numbering': 'per-mode (global Index = per-mode Index + global_offset)',
               'global_offset': GLOBAL_OFFSET,
               'templates': entries}, open(out_path, 'w'), indent=1)
    print(f"Wrote {out_path}")
    return 0


def load_catalog(path):
    """-> list of (mode, index, shape) for pal_ref.generate()."""
    d = json.load(open(path))
    return [(e['mode'], e['index'], tuple((FCHAR.index(f), o) for f, o in e['points']))
            for e in d['templates']]


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
