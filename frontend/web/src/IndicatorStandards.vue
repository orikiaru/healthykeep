<script setup>
import { computed, onBeforeUnmount, onMounted, ref, watch } from "vue";
import BatchStandards from "./BatchStandards.vue";

const props = defineProps({
  providerLabel: { type: Function, required: true },
  admin: Boolean,
  ruleSource: Object,
  sex: { type: String, default: "unknown" },
  reports: { type: Array, required: true },
  providers: { type: Array, required: true },
  api: { type: Function, required: true },
  saveStandard: { type: Function, required: true },
});
const standards = ref([]), mode = ref("browse"), filter = ref(""), groupFilter = ref("");
const rawId = ref(""), inputName = ref(""), inputUnit = ref("");
const provider = ref(""), consent = ref(false), suggestion = ref(null);
const newTarget = "#new";
const target = ref(""), group = ref(""), name = ref(""), units = ref("");
const policy = ref("numeric"), keywords = ref("");
const sexScope = ref("all"), subjectSex = ref("unknown");
const scopeLabels = { all: "男女通用", male: "仅男性", female: "仅女性" };
const removeKeywords = ref([]);
const loading = ref(false), saving = ref(false), suggesting = ref(false), batchBusy = ref(false);
const message = ref(""), error = ref("");
const policyLabels = { numeric: "数值", qualitative: "定性", pressure: "血压" };
const lifetime = new AbortController();
let suggestionRequest;

const groups = computed(() => {
  const grouped = new Map();
  for (const item of standards.value) {
    if (!grouped.has(item.group)) grouped.set(item.group, []);
    grouped.get(item.group).push(item);
  }
  return [...grouped].sort(([a], [b]) => a.localeCompare(b, "zh-CN"));
});
const visibleGroups = computed(() => {
  const query = filter.value.trim().toLowerCase();
  return groups.value.filter(([section]) => !groupFilter.value || section === groupFilter.value)
    .map(([section, items]) => [section, items.filter(item =>
      [item.group, item.name, ...(item.keywords || [])].some(text => text.toLowerCase().includes(query)))])
    .filter(([, items]) => items.length);
});
const rawItems = computed(() => {
  const choices = new Map();
  for (const report of props.reports) {
    for (const metric of report.metrics || []) {
      if (!metric.code?.startsWith("raw/")) continue;
      const sex = report.sex || "unknown";
      const key = JSON.stringify([metric.name, metric.unit || "", sex]);
      if (!choices.has(key)) choices.set(key, { key, name: metric.name, unit: metric.unit || "", sex, day: report.day });
    }
  }
  return [...choices.values()];
});
const existing = computed(() => standards.value.find(item => item.code === target.value));
function uniqueEntries(values) {
  return [...new Set(values.map(value => value.trim()).filter(Boolean))];
}
const chosenKeywords = computed(() => {
  const values = keywords.value.split(/\r?\n/);
  if (mode.value === "match") values.unshift(inputName.value);
  return uniqueEntries(values);
});
async function load() {
  loading.value = true;
  error.value = "";
  try {
    const path = props.admin ? "/api/standards" : "/api/standards?sex=" + encodeURIComponent(props.sex || "unknown");
    const result = await props.api(path, { signal: lifetime.signal });
    standards.value = result.standards || [];
  } catch (failure) {
    if (!lifetime.signal.aborted) error.value = "标准库读取失败：" + failure.message;
  } finally {
    loading.value = false;
  }
}
onMounted(() => {
  const source = props.ruleSource;
  if (props.admin && source) {
    openMode("match");
    const match = rawItems.value.find(item => item.name === source.name && item.unit === source.unit && item.sex === source.sex);
    if (match) {
      rawId.value = match.key;
      selectRaw();
    } else {
      inputName.value = source.name;
      inputUnit.value = source.unit;
      subjectSex.value = source.sex;
    }
  }
  load();
});
watch(() => props.sex, () => { if (!props.admin) load(); });
function clearSuggestion() {
  suggestionRequest?.abort();
  suggestionRequest = null;
  suggesting.value = consent.value = false;
  suggestion.value = null;
}
onBeforeUnmount(() => {
  lifetime.abort();
  clearSuggestion();
});
function resetTarget() {
  target.value = group.value = name.value = units.value = keywords.value = "";
  removeKeywords.value = [];
  policy.value = "numeric";
  sexScope.value = "all";
}
function openMode(next, item) {
  if (saving.value || batchBusy.value || (next !== "browse" && !props.admin)) return;
  clearSuggestion();
  resetTarget();
  mode.value = next;
  rawId.value = inputName.value = inputUnit.value = "";
  provider.value = props.providers[0] || "";
  subjectSex.value = props.sex || "unknown";
  message.value = error.value = "";
  if (next === "create") target.value = newTarget;
  if (item) {
    target.value = item.code;
    sexScope.value = item.sexScope || "all";
    window.scrollTo(0, 0);
  }
}
watch([inputName, inputUnit, subjectSex], () => {
  if (mode.value !== "match") return;
  clearSuggestion();
  resetTarget();
  message.value = error.value = "";
}, { flush: "sync" });
function selectRaw() {
  const item = rawItems.value.find(row => row.key === rawId.value);
  inputName.value = item?.name || "";
  inputUnit.value = item?.unit || "";
  subjectSex.value = item?.sex || props.sex || "unknown";
}
function selectTarget() {
  keywords.value = "";
  sexScope.value = existing.value?.sexScope || "all";
  if (target.value === newTarget) {
    group.value = "";
    name.value = inputName.value;
    units.value = inputUnit.value;
    policy.value = "numeric";
  }
}
async function suggest() {
  if (!props.admin || !inputName.value.trim() || !provider.value || !consent.value || suggesting.value) return;
  const request = new AbortController();
  suggestionRequest = request;
  suggesting.value = true;
  suggestion.value = null;
  error.value = message.value = "";
  try {
    const result = await props.api("/api/standards/suggest", {
      method: "POST", headers: { "Content-Type": "application/json" }, signal: request.signal,
      body: JSON.stringify({ name: inputName.value.trim(), unit: inputUnit.value.trim(), sex: subjectSex.value, provider: provider.value, consent: true }),
    });
    if (request.signal.aborted) return;
    const item = result.code && standards.value.find(row => row.code === result.code);
    if (result.code && !item) throw Error("推荐项目已变更，请重新打开标准库。");
    suggestion.value = {
      code: result.code || "", group: item?.group || result.group,
      name: item?.name || result.name, keyword: result.keyword || inputName.value.trim(),
      sexScope: item?.sexScope || result.sexScope || "all",
    };
  } catch (failure) {
    if (!request.signal.aborted) error.value = failure.message;
  } finally {
    if (suggestionRequest === request) suggesting.value = false;
  }
}
function adoptSuggestion() {
  const candidate = suggestion.value;
  target.value = candidate.code || newTarget;
  selectTarget();
  sexScope.value = candidate.sexScope;
  if (!candidate.code) {
    group.value = candidate.group;
    name.value = candidate.name;
  }
  if (candidate.keyword !== inputName.value.trim()) keywords.value = candidate.keyword;
  clearSuggestion();
  message.value = "已填入推荐，请核对归类结果后确认保存。";
}
async function save() {
  if (!props.admin || saving.value || !target.value || suggestion.value) return;
  saving.value = true;
  error.value = message.value = "";
  const isNew = target.value === newTarget;
  const body = isNew ? {
    code: "", group: group.value.trim(), name: name.value.trim(),
    units: units.value.trim() ? uniqueEntries(units.value.split(/\r?\n/)) : [""],
    policy: policy.value, keywords: chosenKeywords.value,
  } : { code: target.value, keywords: chosenKeywords.value, removeKeywords: removeKeywords.value };
  if (isNew || sexScope.value !== (existing.value?.sexScope || "all")) body.sexScope = sexScope.value;
  try {
    const result = await props.saveStandard(body);
    if (lifetime.signal.aborted) return;
    standards.value = result.standards || [];
    saving.value = false;
    openMode("browse");
    filter.value = groupFilter.value = "";
    message.value = ["已保存到全体成员共用的指标标准库。", result.warning].filter(Boolean).join(" ");
    await load();
  } catch (failure) {
    if (!lifetime.signal.aborted) error.value = failure.message;
  } finally {
    saving.value = false;
  }
}
</script>

<template>
  <section class="standards-panel">
    <div class="standards-heading">
      <div><h1>指标标准库</h1><p>{{ admin ? "维护体检项目的分组、标准名称和别名关键词。" : "可查看标准项目和别名关键词。仅管理员可修改。" }}</p></div>
    </div>
    <div v-if="admin" class="standards-actions">
      <button type="button" :aria-pressed="mode === 'browse'" :disabled="saving || loading || batchBusy" @click="openMode('browse')">浏览标准库</button>
      <button type="button" :aria-pressed="mode === 'create'" :disabled="saving || loading || batchBusy" @click="openMode('create')">新建标准项目</button>
      <button type="button" :aria-pressed="mode === 'match'" :disabled="saving || loading || batchBusy" @click="openMode('match')">归类检查关键词</button>
      <button type="button" :aria-pressed="mode === 'batch'" :disabled="saving || loading || batchBusy" @click="openMode('batch')">批量归类</button>
    </div>
    <p v-if="message" role="status">{{ message }}</p>
    <p v-if="error" role="alert" class="standards-error">{{ error }}
      <button v-if="mode === 'browse'" type="button" class="quiet" @click="load">重新读取</button>
    </p>
    <p v-if="loading" role="status">正在读取标准库…</p>
    <template v-else-if="mode === 'browse'">
      <div class="standards-filters">
        <label>大分组<select v-model="groupFilter" aria-label="大分组"><option value="">全部分组</option>
          <option v-for="[section] in groups" :key="section">{{ section }}</option>
        </select></label>
        <label>搜索标准库<input v-model="filter" type="search" placeholder="分组、项目名称或关键词" /></label>
      </div>
      <p v-if="!visibleGroups.length && !error">没有符合条件的标准项目。</p>
      <section v-for="[section, items] in visibleGroups" :key="section" class="standards-group">
        <h2>{{ section }}</h2>
        <div v-for="item in items" :key="item.code" class="standard-row">
          <div><strong>{{ item.name }}</strong><p>关键词：{{ item.keywords?.join("、") || "暂无" }}</p>
            <small>{{ scopeLabels[item.sexScope || 'all'] }} · {{ policyLabels[item.policy] || item.policy }}<template v-if="item.units?.filter(Boolean).length"> · {{ item.units.filter(Boolean).join("、") }}</template></small></div>
          <button v-if="admin" type="button" class="quiet" :aria-label="'维护' + item.name + '的关键词和适用范围'" @click="openMode('extend', item)">维护项目</button>
        </div>
      </section>
    </template>
    <BatchStandards v-else-if="admin && mode === 'batch'" :reports="reports" :standards="standards" :providers="providers"
      :provider-label="providerLabel" :api="api" :save-standard="saveStandard" @back="openMode('browse')"
      @busy="batchBusy = $event" @saved="standards = $event.standards || standards" />
    <form v-else-if="admin" class="standard-form" @submit.prevent="save">
      <fieldset :disabled="saving">
        <legend>{{ mode === 'match' ? '归类检查关键词' : mode === 'create' ? '新建标准项目' : '维护标准项目' }}</legend>
        <template v-if="mode === 'match'">
          <label>关键词来源<select v-model="rawId" aria-label="关键词来源" @change="selectRaw">
            <option value="">手动输入</option>
            <optgroup v-if="rawItems.length" label="本人档案中的未匹配项目">
              <option v-for="item in rawItems" :key="item.key" :value="item.key">{{ item.name }} · {{ item.unit || "未记单位" }} · {{ item.day }}</option>
            </optgroup>
          </select></label>
          <div class="standard-fields">
            <label>原始检查名称或关键词<input v-model="inputName" :readonly="!!rawId" required maxlength="80" /></label>
            <label>报告单位（选填）<input v-model="inputUnit" :readonly="!!rawId" maxlength="80" /></label>
          </div>
          <div class="standard-ai">
            <label>关键词所在报告的体检人性别<select v-model="subjectSex" :disabled="!!rawId">
              <option value="unknown">未填写</option><option value="male">男</option><option value="female">女</option>
            </select></label>
            <label v-if="providers.length">推荐模型<select v-model="provider" aria-label="推荐模型" @change="clearSuggestion">
              <option v-for="item in providers" :key="item" :value="item">{{ providerLabel(item) }}</option>
            </select></label>
            <label v-if="providers.length" class="standard-consent"><input v-model="consent" type="checkbox" :disabled="suggesting" />
              同意将检查名称、单位、所选体检人性别和适用标准目录发送给模型</label>
            <button v-if="providers.length" type="button" :disabled="!consent || !inputName.trim() || suggesting" @click="suggest">
              {{ suggesting ? "正在推荐…" : "AI 推荐标签" }}</button>
            <p v-else>尚未配置推荐模型，可以手动选择归类。</p>
            <div v-if="suggestion" class="standard-candidate" aria-live="polite">
              <h3>AI 推荐{{ suggestion.code ? "已有项目" : "新建项目" }}</h3>
              <dl><dt>大分组</dt><dd>{{ suggestion.group }}</dd><dt>标准小项目</dt><dd>{{ suggestion.name }}</dd>
                <dt>适用范围</dt><dd>{{ scopeLabels[suggestion.sexScope] }}</dd>
                <dt>拟加入关键词</dt><dd>{{ suggestion.keyword }}</dd></dl>
              <button type="button" @click="adoptSuggestion">采用推荐</button>
              <button type="button" class="quiet" @click="clearSuggestion">放弃推荐</button>
            </div>
          </div>
          <label>归入标准项目<select v-model="target" aria-label="归入标准项目" required @change="selectTarget">
            <option value="" disabled>请选择已有项目或新建项目</option><option :value="newTarget">新建标准项目</option>
            <optgroup v-for="[section, items] in groups" :key="section" :label="section">
              <option v-for="item in items" :key="item.code" :value="item.code">{{ item.name }}</option>
            </optgroup>
          </select></label>
        </template>
        <template v-if="target === newTarget">
          <div class="standard-fields">
            <label>大分组<input v-model="group" list="indicator-groups" required maxlength="80" placeholder="选择或输入分组名称" /></label>
            <datalist id="indicator-groups"><option v-for="[section] in groups" :key="section" :value="section" /></datalist>
            <label>标准小项目名称<input v-model="name" required maxlength="80" /></label>
          </div>
          <label>结果类型<select v-model="policy" aria-label="结果类型">
            <option v-for="(label, key) in policyLabels" :key="key" :value="key">{{ label }}</option>
          </select></label>
          <label>适用单位（每行一个，留空表示无单位）<textarea v-model="units" rows="2"></textarea></label>
        </template>
        <p v-else-if="existing"><strong>{{ existing.group }} / {{ existing.name }}</strong><br />
          现有关键词：{{ existing.keywords?.join("、") || "暂无" }}</p>
        <div v-if="mode === 'extend' && existing?.editableKeywords?.length" class="standard-remove">
          <span>勾选要撤回的自定义关键词</span>
          <label v-for="word in existing.editableKeywords" :key="word">
            <input v-model="removeKeywords" type="checkbox" :value="word" />{{ word }}
          </label>
        </div>
        <template v-if="target">
          <label>项目适用范围<select v-model="sexScope">
            <option v-for="(label, key) in scopeLabels" :key="key" :value="key">{{ label }}</option>
          </select></label>
          <p v-if="mode === 'match'">拟加入原始关键词：<strong>{{ inputName }}</strong></p>
          <label>{{ mode === 'match' ? '其他别名关键词（每行一个，选填）' : '别名关键词（每行一个）' }}
            <textarea v-model="keywords" rows="3"></textarea></label>
          <p>保存后将用于所有成员的报告。请核对检查部位、标本和测量条件等限定词。</p>
          <button type="submit" :disabled="saving || suggesting || !!suggestion || (!chosenKeywords.length && !removeKeywords.length && target !== newTarget && sexScope === (existing?.sexScope || 'all'))">{{ saving ? "保存中…" : "确认保存到标准库" }}</button>
        </template>
        <button type="button" class="quiet" @click="openMode('browse')">取消</button>
      </fieldset>
    </form>
  </section>
</template>

<style scoped>
.standards-panel { background: white; border: 1px solid #d4dfda; border-radius: 8px; padding: clamp(16px, 3vw, 32px); overflow-wrap: anywhere; }
.standards-panel h1 { margin: 0 0 6px; }
.standards-panel p { margin: 6px 0 12px; color: #4a6559; }
.standards-actions { display: flex; flex-wrap: wrap; gap: 6px; margin: 20px 0; }
.standards-actions button { background: #eef3f1; color: #275748; }
.standards-actions button[aria-pressed="true"] { background: #00695b; color: white; }
.standards-filters, .standard-fields { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 16px; }
.standards-filters { margin: 20px 0; }
.standards-panel label { display: block; min-width: 0; color: #355448; font-size: 14px; }
.standards-panel input, .standards-panel select, .standards-panel textarea { display: block; width: 100%; min-width: 0; margin: 6px 0 12px; }
.standards-panel textarea { resize: vertical; font: inherit; padding: 9px; border: 1px solid #acbcb6; border-radius: 4px; }
.standards-group h2 { background: #eef3f1; color: #245444; margin: 20px 0 0; padding: 10px 12px; font-size: 17px; }
.standard-row { display: flex; align-items: center; justify-content: space-between; gap: 8px; padding: 12px; border-bottom: 1px solid #e1e9e5; }
.standard-row p { margin: 4px 0; font-size: 14px; }
.standard-row small { color: #526960; }
.standard-row button { flex-shrink: 0; }
.standard-form { margin: 12px 0 0; padding: 0; max-width: 680px; border: 0; }
.standard-form fieldset { border: 0; padding: 0; margin: 0; min-width: 0; }
.standard-form legend, .standard-candidate h3 { font-size: 18px; font-weight: 650; margin: 0 0 14px; padding: 0; }
.standard-ai { margin: 12px 0 20px; padding: 14px; border: 1px solid #d4dfda; border-radius: 6px; }
.standard-ai label.standard-consent { display: flex; align-items: flex-start; gap: 8px; margin: 12px 0; }
.standard-consent input { width: auto; flex-shrink: 0; margin: 4px 0 0; }
.standard-remove { padding: 10px 0; }
.standard-remove span { font-size: 14px; color: #355448; }
.standard-remove label { display: flex; gap: 8px; align-items: center; padding-top: 6px; }
.standard-remove input { width: auto; margin: 0; }
.standard-candidate { margin-top: 14px; padding-top: 14px; border-top: 1px solid #d4dfda; }
.standard-candidate dl { display: grid; grid-template-columns: auto minmax(0, 1fr); gap: 6px 16px; }
.standard-candidate dt { color: #526960; }
.standard-candidate dd { margin: 0; }
.standards-panel .standards-error { color: #9c3727; }
@media (max-width: 560px) {
  .standards-filters, .standard-fields { grid-template-columns: minmax(0, 1fr); gap: 0; }
  .standards-actions button, .standard-row button { padding: 8px; }
  .standard-row { padding-inline: 2px; }
}
</style>
