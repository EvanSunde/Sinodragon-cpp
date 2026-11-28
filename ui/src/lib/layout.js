// Turns the daemon's layout (rows of key labels in packet order, "NAN" for
// holes) into on-screen key rectangles.
//
// Layout files store packet order, which on many boards runs down the columns.
// Like the terminal preview, a layout with more rows than columns is flipped so
// the board is the right way up. Holes are then handed to a neighbouring key so
// Space, Enter, Backspace and the shifts come out wide, as on the real board.

const WIDE = new Set(['Space', 'Enter', 'Bksp', 'Backspace', 'Backslash', 'Shift', 'Caps', 'Tab', 'Ctrl']);

const PRETTY = {
  Backtick: '`', BracketOpen: '[', BracketClose: ']', Apostrophe: "'", Semicolon: ';',
  Backslash: '\\', Comma: ',', Period: '.', Slash: '/', Minus: '-', Equal: '=',
  Space: '', Bksp: '⌫', Backspace: '⌫', Enter: '⏎', Left: '←', Right: '→', Up: '↑', Down: '↓',
  Win: '❖', PgUp: 'PgUp', PgDn: 'PgDn', PrtSc: 'PrtSc', Caps: 'Caps',
};

export function prettyLabel(label) {
  if (label in PRETTY) return PRETTY[label];
  return label;
}

export function buildGeometry(layout, { transpose = null, keycodes = [] } = {}) {
  if (!layout?.length) return { keys: [], cols: 0, rows: 0 };
  const widest = Math.max(...layout.map((r) => r.length));
  const flip = transpose ?? layout.length > widest;
  const rows = flip ? widest : layout.length;
  const cols = flip ? layout.length : widest;

  // Packet index of every layout cell.
  const offsets = [];
  let acc = 0;
  for (const row of layout) { offsets.push(acc); acc += row.length; }

  const cell = (r, c) => {
    const lr = flip ? c : r;
    const lc = flip ? r : c;
    const label = layout[lr]?.[lc];
    if (label === undefined) return null;
    return { label, index: offsets[lr] + lc };
  };

  const keys = [];
  for (let r = 0; r < rows; r++) {
    const line = [];
    for (let c = 0; c < cols; c++) line.push(cell(r, c));
    // Each key starts one cell wide; holes are then given away.
    const spans = line.map((k, c) => (k && k.label !== 'NAN' ? { ...k, start: c, end: c + 1 } : null));
    let c = 0;
    while (c < cols) {
      if (spans[c]) { c++; continue; }
      let e = c;
      while (e < cols && !spans[e]) e++;
      const left = c > 0 ? spans[c - 1] : null;
      const right = e < cols ? spans[e] : null;
      const ls = left?.label === 'Space', rs = right?.label === 'Space';
      const lw = left && WIDE.has(left.label);
      const rw = right && WIDE.has(right.label);
      if (rs && !ls) right.start = c;
      else if (ls) left.end = e;
      else if (lw && rw) { const mid = Math.floor((c + e) / 2); left.end = mid; right.start = mid; }
      else if (rw) right.start = c;
      else if (left) left.end = e;
      else if (right) right.start = c;
      c = e;
    }
    const seen = new Set();
    for (const s of spans) {
      if (!s || seen.has(s)) continue;
      seen.add(s);
      keys.push({
        index: s.index, label: s.label, pretty: prettyLabel(s.label),
        keycode: keycodes[s.index] ?? null,
        row: r, x: s.start, w: s.end - s.start, y: r,
      });
    }
  }
  // Fix overlaps: a later key that claimed cells owned by an earlier one shrinks.
  for (let r = 0; r < rows; r++) {
    const rowKeys = keys.filter((k) => k.row === r).sort((a, b) => a.x - b.x);
    for (let i = 1; i < rowKeys.length; i++) {
      const prev = rowKeys[i - 1], cur = rowKeys[i];
      if (prev.x + prev.w > cur.x) prev.w = Math.max(1, cur.x - prev.x);
    }
  }
  for (const k of keys) { k.cx = (k.x + k.w / 2) / cols; k.cy = (k.y + 0.5) / rows; }
  keys.sort((a, b) => a.index - b.index);
  return { keys, cols, rows };
}
