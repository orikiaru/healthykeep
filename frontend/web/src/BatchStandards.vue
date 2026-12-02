<script setup>
import {computed, onBeforeUnmount, ref} from "vue";
import {suggestKeyword} from "./keyword-proposals.js";

const props = defineProps({reports:Array, standards:Array, providers:Array, providerLabel:Function, api:Function, saveStandard:Function});
const emit = defineEmits(["back", "saved", "busy"]);
const lifetime = new AbortController();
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
  if (old) old.count++;
  else source.set(id, {id, name, unit, sex, count:1});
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
    units:(proposal?.units || [item.unit]).join("\n"), sexScope:proposal?.sexScope || "all",
    reliable:!!exact || (!!proposal && !!item.unit && unitCounts.get(conflictKey(item.name)).size === 1 && !!proposal.group && !!proposal.name &&
      ["numeric","qualitative","pressure"].includes(proposal.policy) && (proposal.units || []).some(unit => unit.trim() === item.unit) &&
      (!proposal.sexScope || proposal.sexScope === "all" || proposal.sexScope === item.sex)),
    selected:!!exact, reason:exact ? "本地严格匹配，请核对" : proposal ? "本地建议，请核对后勾选" : "待人工选择",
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
function choose(row) { row.reliable = false; row.selected = false; row.error = ""; row.reason = "已手动选择，请核对后勾选"; }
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
        row.standardName = item?.name || result.name || ""; row.sexScope = item?.sexScope || result.sexScope || "all";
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
        sexScope:row.sexScope,keywords:[row.name]} : {code:row.target,keywords:[row.name],removeKeywords:[]};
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
</script>

<template>
  <section class="batch-standards">
    <h2>批量归类未匹配项目</h2>
    <p>仅处理当前档案中的项目。保存会修改全体成员共用的名称关键词；同名不同单位无法分别归类，请核对标本、单位和适用性别。</p>
    <p v-if="!rows.length">当前档案没有未匹配项目。</p>
    <fieldset :disabled="working">
      <div v-if="rows.length && providers.length" class="batch-ai">
        <label>推荐模型<select v-model="provider" @change="consent = false"><option v-for="item in providers" :key="item" :value="item">{{ providerLabel(item) }}</option></select></label>
        <label><input v-model="consent" type="checkbox" />同意将余项的检查名称、单位、体检人性别和适用标准目录发送给模型</label>
        <button type="button" :disabled="!consent || !remaining.length" @click="requestSuggestions">AI 推荐余项（{{ remaining.length }} 次请求）</button>
      </div>
      <button v-if="rows.some(row => row.reliable && !row.done)" type="button" @click="rows.forEach(row => { if (row.reliable && !row.done) row.selected = true; })">选择全部可采用建议</button>
      <article v-for="row in rows" :key="row.id" class="batch-row">
        <h3>{{ row.name }} · {{ row.unit || '未记单位' }} · {{ labels[row.sex] || '未填写' }} · {{ row.count }} 次</h3>
        <p>{{ row.reason }}<span v-if="row.conflict">；同名项目有不同单位，名称归类对所有单位生效。</span></p>
        <p v-if="row.error" role="alert">{{ row.error }}</p><p v-if="row.done" role="status">已保存</p>
        <template v-else>
          <label>归类目标<select v-model="row.target" :aria-label="'归类目标 ' + row.name + ' ' + row.unit + ' ' + row.sex" @change="choose(row)">
            <option value="">请选择</option><option value="#new">新建标准项目</option>
            <option v-for="item in standards" :key="item.code" :value="item.code">{{ item.group }} / {{ item.name }} · {{ (item.units || []).join('、') }} · {{ item.sexScope || 'all' }}</option>
          </select></label>
          <template v-if="row.target === '#new'">
            <label>大分组<input v-model="row.group" :aria-label="'大分组 ' + row.name + ' ' + row.unit" /></label>
            <label>标准小项目名称<input v-model="row.standardName" :aria-label="'标准名称 ' + row.name + ' ' + row.unit" /></label>
            <label>结果类型<select v-model="row.policy"><option value="numeric">数值</option><option value="qualitative">定性</option><option value="pressure">血压</option></select></label>
            <label>适用单位（每行一个）<textarea v-model="row.units" rows="2"></textarea></label>
            <label>项目适用范围<select v-model="row.sexScope"><option value="all">男女通用</option><option value="male">仅男性</option><option value="female">仅女性</option></select></label>
          </template>
          <label><input v-model="row.selected" type="checkbox" :disabled="!row.target" :aria-label="'确认归类 ' + row.name + ' ' + row.unit + ' ' + row.sex" />确认该项目</label>
        </template>
      </article>
      <p v-if="conflicting.size" role="alert">同名项目不能分别归入不同标准，且关键词不能与其他标准重复；请先检查现有标准。</p>
      <p v-if="invalid" role="alert">请完整填写所选新标准的分组和名称。</p>
      <button v-if="rows.length" type="button" :disabled="!selected.length || invalid || !!conflicting.size" @click="save">确认保存所选项目（{{ selected.length }}）</button>
      <button type="button" class="quiet" @click="emit('back')">返回标准库</button>
    </fieldset>
    <p v-if="message" role="status">{{ message }}</p>
  </section>
</template>
<style scoped>
.batch-standards fieldset { border:0; padding:0; min-width:0; }
.batch-standards input[type=checkbox] { display:inline-block; width:auto; margin-right:.5em; }
.batch-ai,.batch-row { border:1px solid #d4dfda; padding:1rem; margin:.75rem 0; }
.batch-row h3 { margin:0 0 .5rem; font-size:1rem; }
.batch-row select,.batch-row input:not([type=checkbox]),.batch-row textarea,.batch-ai select { display:block; max-width:100%; width:100%; margin:.3rem 0 .7rem; }
.batch-row p { margin:.3rem 0; }
</style>
