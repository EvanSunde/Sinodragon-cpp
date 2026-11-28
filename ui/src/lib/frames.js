// Which layer paints each key: the last enabled layer whose keys include it.
// Computed here from the layer list, so it needs nothing from the daemon.
export function ownerOf(layers, geo, zones, solo = null) {
  const owner = [];
  for (const k of geo.keys) owner[k.index] = -1;
  layers.forEach((l, li) => {
    if (l.enabled === false || (solo !== null && solo !== li)) return;
    const z = l.zones || [], ks = l.keys || [];
    let set = null;
    if (z.length || ks.length) {
      set = new Set(ks);
      for (const name of z) for (const label of zones[name] || []) set.add(label);
    }
    for (const k of geo.keys) if (!set || set.has(k.label)) owner[k.index] = li;
  });
  return owner;
}

let nextId = 0;
export const previewId = (prefix = 'p') => `${prefix}${++nextId}`;
