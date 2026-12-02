<script setup>
import { computed, ref, watch, onBeforeUnmount } from "vue";
import RecognitionProgress from "./RecognitionProgress.vue";
import { contextReports, trendData, trendRequestBody } from "../../client/src/pages/archive/trend-model.mjs";

const props = defineProps({
  providerLabel: { type: Function, required: true },
  reports: Array, row: Object, day: String, providers: Array, api: Function,
});
const dialog = ref(null), chosenModel = ref(""), consent = ref(false);
const analysis = ref(""), error = ref(""), waiting = ref(false);
const progress = ref(null);
const historyId = ref(0), historyBusy = ref(false), historyError = ref(""), viewing = ref(false);
let lookup;
const scope = ref("metric"), chosenDays = ref([]), chosenFiles = ref([]);
const emit = defineEmits(["analyzed"]);
const scopeLabels = {
  metric: "仅当前指标的历次结果",
  source: "加上所选导入文件的全部指标",
  report: "加上所选日期整份报告的全部指标",
};
let pending;
const data = computed(() => trendData(props.reports, props.row, props.day));
const code = computed(() => data.value.code);
const history = computed(() => data.value.history);
const observations = computed(() => data.value.observations);
const eligibleReports = computed(() => data.value.eligibleReports);
const fileOptions = computed(() => data.value.files);
const previewReports = computed(() => contextReports(data.value, scope.value, chosenDays.value, chosenFiles.value));
function changeScope() {
  resetAnalysis();
  const last = observations.value.at(-1);
  chosenDays.value = last ? [last.day] : [];
  chosenFiles.value = last?.metric.sourceId ? [Number(last.metric.sourceId)] : [];
}
const panels = computed(() => data.value.panels);
const borrowed = computed(() => data.value.borrowed);
function referenceStyle(label) {
  return { "ref-lower": label.endsWith("下限"), "ref-upper": label.endsWith("上限"), "ref-diastolic": label.startsWith("舒张压") };
}
const preview = computed(() => panels.value.find(group => group.unit === props.row.current?.unit) || panels.value[0]);
function resetAnalysis() {
  lookup?.abort();
  historyBusy.value = false;
  pending?.abort();
  pending = null;
  waiting.value = viewing.value = false;
  analysis.value = error.value = "";
  consent.value = false;
}
function open() {
  resetAnalysis();
  scope.value = "metric";
  changeScope();
  chosenModel.value = props.providers[0] || "";
  dialog.value?.showModal();
  void lookupHistory();
}
watch(() => [code.value, props.day, props.reports], () => {
  resetAnalysis();
  dialog.value?.close();
});
onBeforeUnmount(() => { resetAnalysis(); lookup?.abort(); });
const selection = computed(() => trendRequestBody({ code: code.value, throughDay: props.day, provider: chosenModel.value,
  scope: scope.value, days: chosenDays.value, sourceIds: chosenFiles.value }));
watch(selection, () => { if (dialog.value?.open) void lookupHistory(); });
async function lookupHistory() {
  lookup?.abort();
  const request = lookup = new AbortController();
  historyId.value = 0;
  historyBusy.value = false;
  historyError.value = "";
  analysis.value = error.value = "";
  if (!chosenModel.value || observations.value.length < 2 || (scope.value !== "metric" && !previewReports.value.length)) return;
  historyBusy.value = true;
  try {
    const result = await props.api("/api/trend/history", { method: "POST", headers: { "Content-Type": "application/json" },
      body: JSON.stringify(selection.value), signal: request.signal });
    if (!request.signal.aborted && result.cached) historyId.value = result.historyId;
  } catch (failure) {
    if (!request.signal.aborted) historyError.value = failure.message;
  } finally { if (!request.signal.aborted) historyBusy.value = false; }
}
async function showHistory() {
  if (!historyId.value || waiting.value) return;
  const request = pending = new AbortController();
  waiting.value = viewing.value = true;
  error.value = "";
  try {
    const result = await props.api("/api/analysis/detail?id=" + encodeURIComponent(historyId.value), { signal: request.signal });
    if (!request.signal.aborted) analysis.value = result.summary;
  } catch (failure) {
    if (!request.signal.aborted) error.value = failure.message;
  } finally { if (pending === request) waiting.value = viewing.value = false; }
}
async function analyze() {
  if (!consent.value || waiting.value || historyBusy.value || historyError.value || observations.value.length < 2) return;
  const request = (pending = new AbortController());
  progress.value = null;
  waiting.value = true;
  error.value = "";
  try {
    const result = await props.api("/api/trend", {
      method: "POST", headers: { "Content-Type": "application/json", Accept: "text/event-stream" },
      body: JSON.stringify({ ...trendRequestBody({ code: code.value, throughDay: props.day, provider: chosenModel.value,
        consent: consent.value, scope: scope.value, days: chosenDays.value, sourceIds: chosenFiles.value }),
        ...(historyId.value ? { regenerate: true } : {}) }),
      signal: request.signal,
    }, state => {
      if (!request.signal.aborted) progress.value = {...state, received: performance.now()};
    });
    if (!request.signal.aborted) {
      analysis.value = result.summary;
      historyId.value = result.historyId || 0;
      emit("analyzed");
    }
  } catch (failure) {
    if (!request.signal.aborted) error.value = failure.message;
  } finally {
    if (pending === request) waiting.value = false;
  }
}
</script>

<template>
  <button type="button" class="trend-trigger" :aria-label="row.name + '的历史趋势'" @click="open">
    <svg v-if="preview" viewBox="0 0 300 72" aria-hidden="true" preserveAspectRatio="none">
      <path v-for="line in preview.references" :key="line.label" class="ref-stroke"
        :class="referenceStyle(line.label)" :d="line.path" vector-effect="non-scaling-stroke" />
      <g v-for="(line, index) in preview.lines" :key="line.label" :class="{ secondary: index }">
        <path :d="line.path" fill="none" vector-effect="non-scaling-stroke" />
        <circle v-for="point in line.points" :key="point.day" :cx="point.x" :cy="point.y" r="4" />
      </g>
    </svg>
    <span>历史趋势</span>
  </button>
  <Teleport to="body">
    <dialog ref="dialog" class="trend-dialog" :aria-label="row.name + '的历史趋势'" @close="resetAnalysis">
      <div class="trend-heading">
        <div><h2>{{ row.name }}的历史趋势</h2><p>截至 {{ day }} · {{ observations.length }} 次记录</p></div>
        <button type="button" class="trend-back" autofocus @click="dialog.close()">返回报告</button>
      </div>
      <div v-for="panel in panels" :key="panel.unit + panel.lines.length" class="trend-plot">
        <strong>{{ panel.unit || '未记录单位' }}</strong>
        <span v-for="(line, i) in panel.lines.filter(line => line.points.length)" :key="line.label" :class="{ secondary: i }">{{ line.label }}</span>
        <span v-for="line in panel.references" :key="line.label" class="ref-legend" :class="referenceStyle(line.label)">{{ line.label }}</span>
        <div class="trend-grid">
          <div class="trend-scale"><small>{{ panel.high }}</small><small>{{ panel.low }}</small></div>
          <svg viewBox="0 0 300 72" preserveAspectRatio="none" role="img" :aria-label="row.name + '历次测量与参考值，数据见下表'">
            <g v-for="line in panel.references" :key="line.label" class="ref-series" :class="referenceStyle(line.label)">
              <path class="ref-stroke" :d="line.path" vector-effect="non-scaling-stroke" />
              <circle v-for="point in line.points" :key="point.day" :cx="point.x" :cy="point.y" r="1.8"
                :class="{ borrowed: point.day !== point.source.day }" vector-effect="non-scaling-stroke">
                <title>{{ point.day }} · {{ line.label }} {{ point.value }} {{ panel.unit }} · 来源 {{ point.source.day }}（{{ point.source.raw }}）</title>
              </circle>
            </g>
            <g v-for="(line, index) in panel.lines" :key="line.label" :class="{ secondary: index }">
              <path :d="line.path" fill="none" vector-effect="non-scaling-stroke"/>
              <circle v-for="point in line.points" :key="point.day" :cx="point.x" :cy="point.y" r="2">
                <title>{{ point.day }} · {{ line.label }} {{ point.value }} {{ panel.unit }}</title>
              </circle>
            </g>
          </svg>
        </div>
        <div class="trend-dates"><small>{{ history[0]?.day }}</small><small>{{ history.at(-1)?.day }}</small></div>
      </div>
      <table><thead><tr><th>体检日期</th><th>报告原值</th><th>参考范围</th></tr></thead>
        <tbody><tr v-for="point in observations" :key="point.day"><td>{{ point.day }}</td>
          <td>{{ point.metric.value }} {{ point.metric.unit }}</td><td>{{ point.metric.reference || '—' }}
            <small v-if="borrowed.has(point.day)" class="ref-source">图中借用 {{ borrowed.get(point.day).raw }}（{{ borrowed.get(point.day).day }}）</small>
          </td></tr></tbody>
      </table>
      <section class="trend-ai"><h3>AI 趋势分析</h3>
        <p v-if="observations.length < 2">至少需要两次有原始结果的记录才能分析变化。</p>
        <template v-else>
          <label>分析模型 <select v-model="chosenModel" :disabled="waiting" @change="resetAnalysis">
            <option v-for="provider in providers" :key="provider" :value="provider">{{ providerLabel(provider) }}</option>
          </select></label>
          <label>分析范围 <select v-model="scope" :disabled="waiting" @change="changeScope">
            <option v-for="(label, key) in scopeLabels" :key="key" :value="key"
              :disabled="key === 'source' && !fileOptions.length">{{ label }}</option>
          </select></label>
          <fieldset v-if="scope !== 'metric'" class="trend-selection" :disabled="waiting">
            <legend>{{ scope === "source" ? "选择导入文件（可多选）" : "选择报告日期（可多选）" }}</legend>
            <template v-if="scope === 'source'">
              <label v-for="file in fileOptions" :key="file.id"><input v-model="chosenFiles" type="checkbox"
                :value="file.id" @change="resetAnalysis" /> {{ file.day }} · {{ file.name }}</label>
            </template>
            <template v-else>
              <label v-for="r in eligibleReports" :key="r.day"><input v-model="chosenDays" type="checkbox"
                :value="r.day" @change="resetAnalysis" /> {{ r.day }} · {{ r.metrics.length }} 项</label>
            </template>
          </fieldset>
          <details v-if="previewReports.length"><summary>查看附加发送的指标（{{ previewReports.reduce((n, r) => n + r.metrics.length, 0) }} 项）</summary>
            <div v-for="report in previewReports" :key="report.day"><strong>{{ report.day }}</strong>
              <ul><li v-for="metric in report.metrics" :key="metric.code">{{ metric.name }} · {{ metric.value }} {{ metric.unit }} · 参考范围 {{ metric.reference || '未填写' }}</li></ul>
            </div>
          </details>
          <p v-if="historyBusy">正在检查历史分析…</p>
          <p v-if="historyError" role="alert">历史分析查询失败：{{ historyError }} <button type="button" :disabled="waiting" @click="lookupHistory">重试查询</button></p>
          <button v-if="historyId" type="button" :disabled="waiting" @click="showHistory">查看上次分析</button>
          <label class="trend-consent"><input v-model="consent" type="checkbox" :disabled="waiting" />
            同意将当前指标历史{{ scope === "metric" ? "" : "和上述范围内的检验指标" }}发送给所选模型（日期、项目名、原值、单位和参考范围）</label>
          <button type="button" :disabled="!chosenModel || !consent || waiting || historyBusy || historyError || (scope !== 'metric' && !previewReports.length)" @click="analyze">
            {{ waiting ? '处理中…' : historyId ? '重新分析' : '分析趋势并给出建议' }}</button>
          <RecognitionProgress v-if="waiting && !viewing" trend :state="progress" />
          <p v-if="waiting && !viewing">可以返回档案，分析完成后会保存到历史分析记录。</p>
          <p v-if="viewing" role="status">正在读取上次分析…</p>
          <p v-if="error" role="alert">{{ error }}</p>
          <p v-if="analysis" class="trend-answer" aria-live="polite">{{ analysis }}</p>
        </template>
      </section>
    </dialog>
  </Teleport>
</template>

<style scoped>
.trend-trigger{display:flex;align-items:center;gap:.35rem;margin:.25rem 0 0;padding:0;background:transparent;color:#246c60;font-size:.8rem;text-align:left}
.trend-trigger svg{width:3.3rem;height:1.05rem}
svg g{stroke:#227465;fill:#227465;stroke-width:1.6}svg g.secondary{stroke:#885527;fill:#885527}
.trend-dialog{width:min(35rem,calc(100vw - 2rem));max-height:85dvh;overflow:auto;box-sizing:border-box;border:1px solid #b7cbc3;border-radius:.6rem;padding:clamp(1rem,4vw,1.8rem);color:#19362d;box-shadow:0 1.2rem 4rem #12352b33;background:#fff}
.trend-dialog::backdrop{background:#193a3266}
.trend-heading,.trend-dates,.trend-grid{display:flex;justify-content:space-between;gap:.5rem}
.trend-heading{align-items:flex-start}.trend-heading h2,.trend-ai h3{margin:0}.trend-heading p{margin:.4rem 0 1rem;color:#536d63}
.trend-back{background:#eef5f1;color:#24584b;white-space:nowrap}.trend-plot{margin:.5rem 0 1.2rem}
.trend-plot>span{margin-left:.7rem;font-size:.8rem;color:#246c60}.trend-plot>span.secondary{color:#885527}
.trend-trigger,.trend-plot{--ref-color:#77569a}.ref-lower{--ref-color:#356a9a}.ref-upper{--ref-color:#9a5823}
svg .ref-series{stroke:var(--ref-color);fill:var(--ref-color);stroke-width:1}.ref-stroke{fill:none;stroke:var(--ref-color);stroke-width:1.3;stroke-dasharray:5 3}
svg .ref-diastolic .ref-stroke,.ref-stroke.ref-diastolic{stroke-dasharray:2 3}.ref-series circle.borrowed{fill:white}
.trend-plot>.ref-legend{display:inline-flex;align-items:center;gap:.25rem;color:var(--ref-color)}.ref-legend::before{content:"";width:.9rem;border-top:2px dashed currentColor}.ref-legend.ref-diastolic::before{border-top-style:dotted}
.ref-source{display:block;margin-top:.2rem;color:#52695f;font-size:.75rem}
.trend-grid{margin-top:.45rem}.trend-scale{display:flex;flex-direction:column;justify-content:space-between;color:#62756b}
.trend-grid svg{height:6.5rem;width:100%;background:repeating-linear-gradient(to top,#dce6e1 0 1px,transparent 1px 50%);border-bottom:1px solid #dce6e1}
.trend-dates{color:#62756b;margin:.3rem 0 0 2rem}.trend-ai{border-top:1px solid #d2e0d9;margin-top:1.2rem;padding-top:1rem}
.trend-ai label{display:block;margin:.65rem 0}.trend-ai label input{display:inline;width:auto;margin:0}.trend-answer{white-space:pre-wrap;line-height:1.65}
@media(max-width:560px){.trend-trigger{flex-wrap:wrap}.trend-trigger svg{width:2.5rem}}
@media print{.trend-trigger span,.trend-dialog{display:none}.trend-trigger{pointer-events:none}}
.trend-selection { margin: .75rem 0; border: 1px solid #d2e0d9; border-radius: 5px; padding: .3rem .75rem; max-height: 13rem; overflow: auto; }
</style>
