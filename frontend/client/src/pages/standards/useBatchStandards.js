import {computed, onBeforeUnmount, ref} from "vue";
import { suggestKeyword } from "../../../../web/src/keyword-proposals.js";
import { createScope } from "./standard-request.js";

export function useBatchStandards(props, emit) {
  const lifetime = createScope();
  const rows = ref([]), provider = ref(props.providers[0] || ""), consent = ref(false);
  const working = ref(false), message = ref("");
  const labels = {unknown:"未填写", male:"男", female:"女"};
  const key = value => (value || "").trim().toLowerCase();
  const conflictKey = value => key(value).normalize("NFKC");
  const distinct = values => [...new Set(values)];
  const source = new Map();
  for (const report of props.reports) for (const metric of report.metrics || []) {
    if (!metric.code?.startsWith("raw/") || !metric.name?.trim()) continue;
    const name = metric.name.trim(), unit = (metric.unit || "").trim(), sex = report.sex || "unknown";
    const id = JSON.stringify([name, unit, sex]);
    const old = source.get(id);
    if (old) { old.count++; old.sourcePrivate ||= !!metric.isPrivate; }
    else source.set(id, {id, name, unit, sex, count:1, sourcePrivate:!!metric.isPrivate});
  }
  const unitCounts = new Map();
  for (const item of source.values()) {
    const name = conflictKey(item.name);
    if (!unitCounts.has(name)) unitCounts.set(name, new Set());
    unitCounts.get(name).add(item.unit);
  }
  function strictMatch(item) {
    if (unitCounts.get(conflictKey(item.name)).size !== 1 || !item.unit) return null;
    const base = item.name.replace(/(?:测定|检测)$/, "");
    const matches = props.standards.filter(standard => {
      const names = [standard.name, ...(standard.keywords || [])];
      return names.some(name => key(name) === key(item.name) || (base !== item.name && key(name) === key(base)));
    });
    if (matches.length !== 1) return null;
    const standard = matches[0], scope = standard.sexScope || "all";
    if (scope !== "all" && scope !== item.sex) return null;
    if (!(standard.units || []).some(unit => unit && unit.trim() === item.unit)) return null;
    return standard;
  }
  for (const item of source.values()) {
    const exact = strictMatch(item);
    const proposal = exact || suggestKeyword(item, props.standards);
    rows.value.push({...item, target:exact?.code || proposal?.code || (proposal ? "#new" : ""),
      group:proposal?.group || "", standardName:proposal?.name || "", policy:proposal?.policy || "numeric",
      units:(proposal?.units || [item.unit]).join("\n"), sexScope:proposal?.sexScope || "all", isPrivate:!!item.sourcePrivate || !!proposal?.isPrivate,
      reliable:!item.sourcePrivate && !proposal?.isPrivate && (!!exact || (!!proposal && !!item.unit && unitCounts.get(conflictKey(item.name)).size === 1 && !!proposal.group && !!proposal.name &&
        ["numeric","qualitative","pressure"].includes(proposal.policy) && (proposal.units || []).some(unit => unit.trim() === item.unit) &&
        (!proposal.sexScope || proposal.sexScope === "all" || proposal.sexScope === item.sex))),
      selected:!!exact && !item.sourcePrivate && !proposal?.isPrivate, reason:exact ? "本地严格匹配，请核对" : proposal ? "本地建议，请核对后勾选" : "待人工选择",
      conflict:unitCounts.get(conflictKey(item.name)).size > 1, error:"", done:false});
  }
  // 同一份报告中若两个原始项目会归入同一标准，后台仍会保留歧义，不能自动采用。
  for (const report of props.reports) {
    const metrics = report.metrics || [];
    for (const row of rows.value.filter(item => item.reliable && item.target && item.target !== "#new")) {
      if (!metrics.some(metric => metric.code?.startsWith("raw/") && key(metric.name) === key(row.name))) continue;
      const collides = metrics.filter(metric => metric.code === row.target ||
        (metric.code?.startsWith("raw/") && rows.value.some(other => other.target === row.target && key(other.name) === key(metric.name)))).length > 1;
      if (collides) { row.reliable = row.selected = false; row.reason = "同一报告存在归类歧义，请人工核对"; }
    }
  }
  const remaining = computed(() => rows.value.filter(row => !row.done && !row.target));
  const selected = computed(() => rows.value.filter(row => !row.done && row.selected));
  const conflicting = computed(() => {
    const names = new Map(), bad = new Set();
    for (const row of rows.value.filter(item => item.done || item.selected)) {
      const signature = row.target === "#new" ? JSON.stringify([row.group.trim(),row.standardName.trim()]) : row.target;
      const name = conflictKey(row.name);
      if (!row.done && props.standards.some(item => item.code !== row.target && [item.name, ...(item.keywords || [])].some(word => conflictKey(word) === name))) bad.add(name);
      if (names.has(name) && names.get(name) !== signature) bad.add(name);
      else names.set(name, signature);
    }
    return bad;
  });
  const invalid = computed(() => selected.value.some(row => !row.target || (row.target === "#new" && (!row.group.trim() || !row.standardName.trim()))));
  function choose(row) {
    const item = props.standards.find(standard => standard.code === row.target);
    row.isPrivate = !!row.sourcePrivate || !!item?.isPrivate;
    row.reliable = false; row.selected = false; row.error = ""; row.reason = "已手动选择，请核对后勾选";
  }
  function setWorking(value) { working.value = value; emit("busy", value); }
  async function requestSuggestions() {
    if (!consent.value || !provider.value || working.value || !remaining.value.length) return;
    const queue = [...remaining.value];
    setWorking(true); message.value = `将依次请求 ${queue.length} 次模型建议；每项可能消耗一次额度。`;
    try {
      for (const row of queue) {
        if (lifetime.signal.aborted) break;
        row.error = "";
        try {
          const result = await props.api("/api/standards/suggest", {method:"POST", headers:{"Content-Type":"application/json"}, signal:lifetime.signal,
            body:JSON.stringify({name:row.name,unit:row.unit,sex:row.sex,provider:provider.value,consent:true})});
          if (lifetime.signal.aborted) break;
          const item = result.code && props.standards.find(standard => standard.code === result.code);
          if (result.code && !item) throw Error("推荐项目已变更，请重新打开标准库。");
          row.target = item?.code || "#new"; row.group = item?.group || result.group || "";
          row.standardName = item?.name || result.name || ""; row.sexScope = item?.sexScope || result.sexScope || "all"; row.isPrivate = !!row.sourcePrivate || (item ? !!item.isPrivate : !!result.isPrivate);
          row.policy = item?.policy || "numeric"; row.units = (item?.units || [row.unit]).join("\n");
          row.reason = "AI 建议，请核对后勾选"; row.reliable = false; row.selected = false;
        } catch (error) {
          if (lifetime.signal.aborted) break;
          row.error = error.message;
          if (error.status === 429 || error.status === 401) { message.value = "模型额度或登录状态不可用，已停止后续请求；其余项目仍可手动处理。"; break; }
        }
      }
    } finally { setWorking(false); }
  }
  async function save() {
    if (working.value || !selected.value.length || invalid.value || conflicting.value.size) return;
    const queue = [...selected.value];
    setWorking(true); message.value = "正在逐项保存；已成功的项目不会因后续失败回滚。";
    let succeeded = 0, failed = 0, warning = "";
    try {
      for (const row of queue) {
        if (lifetime.signal.aborted) break;
        const body = row.target === "#new" ? {code:"",group:row.group.trim(),name:row.standardName.trim(),policy:row.policy,
          units:distinct(row.units.split(/\r?\n/).map(value => value.trim()).filter(Boolean)).length ? distinct(row.units.split(/\r?\n/).map(value => value.trim()).filter(Boolean)) : [""],
          sexScope:row.sexScope,isPrivate:!!row.isPrivate,keywords:[row.name]} : {code:row.target,keywords:[row.name],removeKeywords:[]};
        try {
          const result = await props.saveStandard(body, {deferRefresh:true});
          if (lifetime.signal.aborted) break;
          if (row.target === "#new") {
            const created = (result.standards || []).find(item => item.group === body.group && item.name === body.name);
            if (created?.code) row.target = created.code;
          }
          row.done = true; row.selected = false; row.error = ""; succeeded++;
          if (result.warning) warning = result.warning;
          emit("saved", result);
        } catch (error) { if (!lifetime.signal.aborted) { row.error = error.message; failed++; } }
      }
      if (succeeded && !lifetime.signal.aborted) {
        try { const refreshed = await props.saveStandard(null, {flush:true}); warning = refreshed.warning || warning; }
        catch (error) { warning = error.message; }
      }
      if (!lifetime.signal.aborted) message.value = `已保存 ${succeeded} 项，失败 ${failed} 项；失败项可修改后重试。${warning}`;
    } finally { setWorking(false); }
  }
  onBeforeUnmount(() => lifetime.abort());
  return {
    rows, provider, consent, working, message, labels, remaining,
    selected, conflicting, invalid, choose, requestSuggestions, save
  };
}
