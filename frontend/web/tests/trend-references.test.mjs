import assert from "node:assert/strict";
import test from "node:test";
import { referenceLines, resolveReferences } from "../src/trend-references.mjs";

function visits(entries) {
  return entries.map(([day, reference]) => ({ day, time: Date.parse(day), metric: { reference } }));
}

test("单一参考值延续到空白日期，来源和报告原文均保留", () => {
  const rows = visits([["2026-11-29", "60"], ["2026-11-30", ""], ["2026-12-01", "—"]]);
  const resolved = resolveReferences(rows, "kg", false);
  assert.deepEqual(resolved.map(row => row.source.day), Array(3).fill("2026-11-29"));
  assert.deepEqual(resolved.map(row => row.metric.reference), ["60", "", "—"]);
  const [line] = referenceLines(resolved, time => (time - rows[0].time) / 86400000, value => value);
  assert.equal(line.label, "参考值");
  assert.equal(line.path.trim(), "M0 60 H0.5 V60 H1 H1.5 V60 H2");
});

test("前后都能补线，按日期距离选来源，等距优先较早的报告", () => {
  const rows = visits([["2026-01-01", ""], ["2026-01-03", "50~70"], ["2026-01-08", ""],
    ["2026-01-12", ""], ["2026-01-13", "52 至 73"], ["2026-02-01", ""]]);
  const resolved = resolveReferences(rows, "kg", false);
  assert.deepEqual(resolved.map(row => row.source.raw), ["50~70","50~70","50~70","52 至 73","52 至 73","52 至 73"]);
  const [lower, upper] = referenceLines(resolved, time => time, value => value);
  assert.deepEqual(lower.points.map(point => point.value), [50,50,50,52,52,52]);
  assert.deepEqual(upper.points.map(point => point.value), [70,70,70,73,73,73]);
});

test("单侧界限只绘对应的一侧，不跨定性参考或单位切换连线", () => {
  const rows = visits([["2026-01-01","-2～1"],["2026-01-02","≤ 1.5 kg"],["2026-01-03","分年龄"],
    ["2026-01-04",">=0"],["2026-01-05","2-1"],["2026-01-06","正常"]]);
  const resolved = resolveReferences(rows, "kg", false);
  assert.deepEqual(resolved.map(row => row.source.values), [{下限:-2,上限:1},{上限:1.5},null,{下限:0},null,null]);
  assert.equal(referenceLines(resolved, time=>time, value=>value).find(line=>line.label==="下限").path.match(/M/g).length,2);
  const otherUnit = resolveReferences(visits([["2026-01-01","1 mg/dL"],["2026-01-02",""]]), "mmol/L", false);
  assert.deepEqual(referenceLines(otherUnit, time=>time, value=>value), []);
  const separated = resolveReferences(rows.slice(0,2).map((row, i) => ({...row,index:i*2})), "kg", false);
  assert.equal(referenceLines(separated, time=>time, value=>value).find(line=>line.label==="上限").path.match(/M/g).length,2);
  assert.equal(resolveReferences(visits([["2026-01-01",""]]), "kg", false)[0].source,null);
});

test("不同体检人性别之间不补参考值也不连参考线", () => {
  const rows=visits([["2026-01-01","10"],["2026-01-02","20"],["2026-01-03",""],["2026-01-04",""]]);
  ["male","female","male","unknown"].forEach((sex,i) => { rows[i].sex = sex; });
  const resolved=resolveReferences(rows,"",false);
  assert.deepEqual(resolved.map(row => row.source?.raw || null), ["10","20","10",null]);
  const [line]=referenceLines(resolved, time=>time, value=>value);
  assert.equal(line.path.match(/M/g).length,3);
});

test("血压上下限按分量解析，含义不明确的参考保留原文", () => {
  const rows = visits([["2026-01-01","90/60–140/90 mmHg"],["2026-01-02","90-139/60-89"],
    ["2026-01-03","收缩压 ≤135；舒张压 ≤85"],["2026-01-04","120/80"],["2026-01-05","<140/90"],["2026-01-06","120"]]);
  const values=resolveReferences(rows,"mmHg",true).map(row=>row.source.values);
  assert.deepEqual(values,[
    {收缩压下限:90,收缩压上限:140,舒张压下限:60,舒张压上限:90},
    {收缩压下限:90,收缩压上限:139,舒张压下限:60,舒张压上限:89},
    {收缩压上限:135,舒张压上限:85}, {收缩压参考值:120,舒张压参考值:80}, null, null,
  ]);
});
