const number = /[+-]?(?:\d+(?:\.\d+)?|\.\d+)/.source;
const separator = /\s*(?:-|~|–|—|至)\s*/.source;
const single = new RegExp("^(" + number + ")$");
const range = new RegExp("^(" + number + ")" + separator + "(" + number + ")$");
const limit = new RegExp("^(<=|>=|≤|≥|<|>)\\s*(" + number + ")$");
const pressureRange = new RegExp("^(" + number + ")\\s*/\\s*(" + number + ")" +
  separator + "(" + number + ")\\s*/\\s*(" + number + ")$");

function limits(low, high) {
  return Number(low) <= Number(high) ? { 下限: Number(low), 上限: Number(high) } : null;
}

function scalar(text) {
  let match = text.match(range);
  if (match) return limits(match[1], match[2]);
  match = text.match(limit);
  if (match) return { [/^[<≤]/.test(match[1]) ? "上限" : "下限"]: Number(match[2]) };
  match = text.match(single);
  return match ? { 参考值: Number(match[1]) } : null;
}

function parseReference(raw, unit, pressure) {
  let text = raw.normalize("NFKC").replaceAll("−", "-").trim();
  const suffix = unit.normalize("NFKC");
  if (suffix && text.endsWith(suffix)) text = text.slice(0, -suffix.length).trim();
  if (!pressure) return scalar(text);
  const paired = text.match(pressureRange);
  const labelled = text.match(/^收缩压\s*:?\s*(.+?)[,;、\s]+舒张压\s*:?\s*(.+)$/);
  const pair = labelled ? labelled.slice(1) : text.split("/").map(value => value.trim());
  if (!paired && pair.length !== 2) return null;
  const systolic = paired ? limits(paired[1], paired[3]) : scalar(pair[0]);
  const diastolic = paired ? limits(paired[2], paired[4]) : scalar(pair[1]);
  if (!systolic || !diastolic) return null;
  // "<140/90" doesn't specify a separate operator for the second reading.
  if (!labelled && !paired && ("参考值" in systolic) !== ("参考值" in diastolic)) return null;
  return Object.fromEntries([
    ...Object.entries(systolic).map(([name, value]) => ["收缩压" + name, value]),
    ...Object.entries(diastolic).map(([name, value]) => ["舒张压" + name, value]),
  ]);
}

// Rows belong to one metric, unit and reading type, in ascending report-date order.
export function resolveReferences(rows, unit, pressure) {
  const recorded = rows.map(row => {
    const raw = (row.metric.reference || "").trim();
    if (/^(?:|[-–—/]+|暂无|未提供)$/.test(raw)) return null;
    return { day: row.day, time: row.time, raw, values: parseReference(raw, unit, pressure) };
  });
  const next = new Map();
  const following = recorded.map(() => null);
  for (let index = rows.length - 1; index >= 0; index--) {
    const sex = rows[index].sex || "unknown";
    if (recorded[index]) next.set(sex, recorded[index]);
    following[index] = next.get(sex) || null;
  }
  const preceding = new Map();
  return rows.map((row, index) => {
    const sex = row.sex || "unknown";
    if (recorded[index]) preceding.set(sex, recorded[index]);
    const previous = preceding.get(sex);
    const later = following[index];
    const source = !previous || (later && later.time - row.time < row.time - previous.time) ? later : previous;
    return { ...row, source };
  });
}

export function referenceLines(rows, x, y) {
  const lines = new Map();
  for (const [index, row] of rows.entries()) {
    for (const [label, value] of Object.entries(row.source?.values || {})) {
      if (!lines.has(label)) lines.set(label, { label, path: "", points: [], segments: [] });
      const line = lines.get(label);
      const previous = line.points.at(-1);
      const point = { day: row.day, sex: row.sex || "unknown", index: row.index ?? index, x: x(row.time), y: y(value), value, source: row.source };
      if (previous && previous.index === point.index - 1 && previous.sex === point.sex) {
        // Each visit keeps its reported value across its own segment.
        const middle = (previous.x + point.x) / 2;
        line.segments.push([previous.x, previous.y, middle, previous.y], [middle, previous.y, middle, point.y], [middle, point.y, point.x, point.y]);
        line.path += " H" + middle + " V" + point.y + " H" + point.x;
      } else {
        line.path += " M" + point.x + " " + point.y;
      }
      line.points.push(point);
    }
  }
  return [...lines.values()];
}
