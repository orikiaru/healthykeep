<script setup>
import { computed, onBeforeUnmount, ref, watch } from 'vue'
import { request } from '../../services/session.js'
import AiProgress from '../../components/AiProgress.vue'
import { formatMetric } from './report-model.js'
import { contextReports, panelFigure, trendData, trendRequestBody } from './trend-model.mjs'

defineOptions({ options: { styleIsolation: 'apply-shared' } })
const props = defineProps({
  row: { type: Object, required: true },
  reports: { type: Array, required: true },
  day: { type: String, required: true },
  providers: { type: Array, default: () => [] },
})
const emit = defineEmits(['back', 'analyzed'])
const data = computed(() => trendData(props.reports, props.row, props.day))
const figures = computed(() => data.value.panels.map(panelFigure))
const provider = ref('')
const scope = ref('metric')
const days = ref([])
const files = ref([])
const consent = ref(false)
const previewOpen = ref(false)
const busy = ref(false)
const summary = ref('')
const error = ref('')
const historyId = ref(0)
const historyBusy = ref(false)
const historyError = ref('')
const viewing = ref(false)
const progress = ref(null)
let lookupGeneration = 0
let generation = 0
const scopes = computed(() => [
  { value: 'metric', label: '仅当前指标的历次结果' },
  ...(data.value.files.length ? [{ value: 'source', label: '加上所选导入文件的全部指标' }] : []),
  { value: 'report', label: '加上所选日期整份报告的全部指标' },
])
const scopeIndex = computed(() => Math.max(0, scopes.value.findIndex(choice => choice.value === scope.value)))
const providerNames = computed(() => props.providers.map(item => item === 'GPT' ? 'ChatGPT' : item))
const providerIndex = computed(() => Math.max(0, props.providers.indexOf(provider.value)))
const preview = computed(() => contextReports(data.value, scope.value, days.value, files.value))
const previewCount = computed(() => preview.value.reduce((sum, report) => sum + report.metrics.length, 0))
const canAnalyze = computed(() => !busy.value && !historyBusy.value && !historyError.value && consent.value && Boolean(provider.value) &&
  data.value.observations.length >= 2 && (scope.value === 'metric' || previewCount.value > 0))
const observations = computed(() => data.value.observations.map(point => ({
  day: point.day, metric: point.metric, source: data.value.borrowed.get(point.day),
})))

function resetAnalysis() {
  ++generation
  busy.value = viewing.value = consent.value = previewOpen.value = false
  progress.value = null
  error.value = summary.value = ''
}
function chooseScope(value) {
  resetAnalysis()
  scope.value = value
  const points = data.value.observations
  const last = points[points.length - 1]
  days.value = last ? [last.day] : []
  files.value = last?.metric.sourceId ? [Number(last.metric.sourceId)] : []
}
function chooseProvider(event) {
  resetAnalysis()
  provider.value = props.providers[Number(event.detail.value)]
}
function chooseContext(event) {
  resetAnalysis()
  if (scope.value === 'report') days.value = event.detail.value
  if (scope.value === 'source') files.value = event.detail.value.map(Number)
}
watch(() => [props.row, props.reports, props.day, props.providers], () => {
  provider.value = props.providers[0] || ''
  chooseScope('metric')
}, { immediate: true })
const selection = computed(() => trendRequestBody({ code: data.value.code, throughDay: props.day, provider: provider.value,
  scope: scope.value, days: days.value, sourceIds: files.value }))
async function lookupHistory() {
  const body = selection.value
  const ticket = ++lookupGeneration
  historyId.value = 0
  historyBusy.value = false
  historyError.value = ''
  summary.value = ''
  error.value = ''
  if (!body.provider || observations.value.length < 2 || (scope.value !== 'metric' && !previewCount.value)) return
  historyBusy.value = true
  try {
    const result = await request('/api/trend/history', body, 'POST')
    if (ticket === lookupGeneration && result.cached) historyId.value = result.historyId
  } catch (cause) {
    if (ticket === lookupGeneration) historyError.value = cause.message
  } finally {
    if (ticket === lookupGeneration) historyBusy.value = false
  }
}
watch(selection, lookupHistory, { immediate: true })
onBeforeUnmount(() => { ++generation; ++lookupGeneration })

async function showHistory() {
  if (!historyId.value || busy.value) return
  const ticket = ++generation
  busy.value = viewing.value = true
  error.value = ''
  try {
    const result = await request('/api/analysis/detail?id=' + encodeURIComponent(historyId.value))
    if (ticket === generation) summary.value = result.summary
  } catch (cause) {
    if (ticket === generation) error.value = cause.message
  } finally {
    if (ticket === generation) busy.value = viewing.value = false
  }
}

async function analyze() {
  if (!canAnalyze.value) return
  const ticket = ++generation
  busy.value = true
  progress.value = null
  error.value = ''
  const body = trendRequestBody({ code: data.value.code, throughDay: props.day, provider: provider.value,
    consent: consent.value, scope: scope.value, days: days.value, sourceIds: files.value })
  if (historyId.value) body.regenerate = true
  try {
    const result = await request('/api/trend', body, 'POST', { onProgress: state => { if (ticket === generation) progress.value = state } })
    if (ticket === generation) {
      summary.value = result.summary
      historyId.value = result.historyId || 0
      emit('analyzed')
    }
  } catch (cause) {
    if (ticket === generation) error.value = cause.message
  } finally {
    if (ticket === generation) busy.value = false
  }
}
</script>

<template>
  <view class="trend-view">
    <button class="client-quiet back" @click="emit('back')">← 返回报告</button>
    <view class="view-title">{{ row.name }}的历史趋势</view>
    <view class="muted">截至 {{ day }} · {{ observations.length }} 次记录</view>
    <view v-for="panel in figures" :key="panel.key" class="plot">
      <view class="legend">
        <text class="unit">{{ panel.unit || '未记录单位' }}</text>
        <view v-for="series in panel.series" :key="series.label" class="legend-item">
          <view class="legend-line" :style="{ borderTopColor: series.color, borderTopStyle: series.stroke }"></view>
          <text>{{ series.label }}</text>
        </view>
      </view>
      <view class="graph-row">
        <view class="scale"><text>{{ panel.high }}</text><text>{{ panel.low }}</text></view>
        <view class="chart-frame">
          <view class="chart">
            <view class="guide guide-middle"></view>
            <view class="guide guide-bottom"></view>
            <view v-for="series in panel.series" :key="series.label">
              <view v-for="(style, index) in series.segments" :key="index" class="segment" :style="style"></view>
              <view v-for="point in series.points" :key="point.day" class="point" :class="{ 'reference-point': series.reference }" :style="point.style"></view>
            </view>
          </view>
          <view class="dates"><text>{{ panel.from }}</text><text>{{ panel.to }}</text></view>
        </view>
      </view>
    </view>
    <view class="records">
      <view class="data-row table-head"><text class="day-cell">体检日期</text><text class="cell">报告原值</text><text class="cell">参考范围</text></view>
      <view v-for="point in observations" :key="point.day" class="data-row">
        <text class="day-cell">{{ point.day }}</text><text class="cell">{{ formatMetric(point.metric) }}</text>
        <view class="cell">
          <text>{{ point.metric.reference || '—' }}</text>
          <text v-if="point.source" class="ref-note">图中借用 {{ point.source.raw }}（{{ point.source.day }}）</text>
        </view>
      </view>
    </view>
    <view class="ai-section">
      <view class="heading">AI 趋势分析</view>
      <view v-if="observations.length < 2" class="muted">至少需要两次有原始结果的记录才能分析趋势。</view>
      <view v-else-if="!providers.length" class="muted">当前没有可用的分析模型。</view>
      <template v-else>
        <view class="choice"><text>分析模型</text>
          <picker :range="providerNames" :value="providerIndex" :disabled="busy" @change="chooseProvider"><view class="select-box">{{ providerNames[providerIndex] }}　⌄</view></picker>
        </view>
        <view class="choice"><text>分析范围</text>
          <picker :range="scopes" range-key="label" :value="scopeIndex" :disabled="busy" @change="chooseScope(scopes[$event.detail.value].value)"><view class="select-box">{{ scopes[scopeIndex].label }}　⌄</view></picker>
        </view>
        <checkbox-group v-if="scope === 'report'" class="selection" @change="chooseContext">
          <view>选择报告日期（可多选）</view>
          <label v-for="report in data.eligibleReports" :key="report.day" class="check"><checkbox :value="report.day" :checked="days.includes(report.day)" :disabled="busy" />{{ report.day }} · {{ report.metrics.length }} 项</label>
        </checkbox-group>
        <checkbox-group v-if="scope === 'source'" class="selection" @change="chooseContext">
          <view>选择导入文件（可多选）</view>
          <label v-for="file in data.files" :key="file.id" class="check"><checkbox :value="String(file.id)" :checked="files.includes(file.id)" :disabled="busy" />{{ file.day }} · {{ file.name }}</label>
        </checkbox-group>
        <button v-if="previewCount" class="client-quiet" @click="previewOpen = !previewOpen">{{ previewOpen ? '收起' : '查看' }}附加发送的指标（{{ previewCount }} 项）</button>
        <view v-if="previewOpen" class="preview">
          <view v-for="report in preview" :key="report.day">
            <view class="unit">{{ report.day }}</view>
            <view v-for="(metric, index) in report.metrics" :key="index">{{ metric.name }} · {{ formatMetric(metric) }} · 参考范围 {{ metric.reference || '未填写' }}</view>
          </view>
        </view>
        <text v-if="historyBusy" class="muted result">正在检查历史分析…</text>
        <view v-if="historyError" class="error result">历史分析查询失败：{{ historyError }} <button class="client-quiet" :disabled="busy" @click="lookupHistory">重试查询</button></view>
        <button v-if="historyId" class="client-quiet" :disabled="busy" @click="showHistory">查看上次分析</button>
        <checkbox-group @change="consent = $event.detail.value.length > 0"><label class="check"><checkbox value="agree" :checked="consent" :disabled="busy" />同意将当前指标历史{{ scope === 'metric' ? '' : '和所选范围内的指标' }}发送给所选模型（含日期、项目名、原值、单位和参考范围）</label></checkbox-group>
        <button class="client-primary" :disabled="!canAnalyze" :loading="busy" @click="analyze">{{ busy ? '处理中…' : historyId ? '重新分析' : '分析趋势并给出建议' }}</button>
        <text v-if="viewing" class="muted result">正在读取上次分析…</text>
        <AiProgress v-else-if="busy" kind="trend" :state="progress" />
        <text v-if="error" class="error result">{{ error }}</text>
        <text v-if="summary" selectable class="result">{{ summary }}</text>
      </template>
    </view>
  </view>
</template>

<style scoped>
.trend-view { padding: clamp(16px, 4vw, 34px); background: #fff; border: 1px solid #d4dfda; }
.back { padding-left: 0; }
.view-title { margin: 8px 0; font-size: 24px; font-weight: 700; }
.heading { margin: 14px 0; font-size: 20px; font-weight: 700; }
.muted, .dates, .scale, .ref-note { color: #597168; font-size: 13px; }
.plot { margin: 22px 0; }
.legend, .legend-item, .graph-row, .choice, .check { display: flex; align-items: center; gap: 7px; }
.legend { flex-wrap: wrap; gap: 6px 12px; margin-bottom: 8px; }
.unit, .table-head { font-weight: 700; }
.legend-item { font-size: 12px; }
.legend-line { width: 16px; height: 0; border-top-width: 2px; }
.graph-row { align-items: stretch; gap: 5px; }
.scale, .dates { display: flex; justify-content: space-between; }
.scale { flex-direction: column; padding: 2% 0 22px; }
.chart-frame { flex: 1; min-width: 0; }
.chart { width: 100%; height: 0; padding-top: 24%; position: relative; box-sizing: content-box; }
.guide, .segment, .point { position: absolute; }
.guide { width: 100%; border-top: 1px solid #d7e3dc; }
.guide-middle { top: 50%; }
.guide-bottom { top: 93%; }
.segment { height: 0; transform-origin: 0 0; }
.point { width: 6px; height: 6px; box-sizing: border-box; border-radius: 50%; transform: translate(-50%, -50%); border: 1px solid; }
.reference-point { width: 4px; height: 4px; }
.dates { margin-top: 3px; }
.data-row { display: flex; border-bottom: 1px dashed #c2cac6; }
.day-cell, .cell { padding: 9px 5px; min-width: 0; overflow-wrap: anywhere; }
.day-cell { flex: 0 0 86px; }
.cell { flex: 1; }
.table-head { background: #eff2f1; }
.ref-note, .result { display: block; margin-top: 5px; }
.ai-section { margin-top: 22px; border-top: 1px solid #d4dfda; }
.choice { flex-wrap: wrap; margin: 12px 0; }
.select-box, .selection { padding: 8px 10px; border: 1px solid #acbcb6; border-radius: 4px; }
.check { margin: 12px 0; align-items: flex-start; }
.preview { padding: 12px; background: #f2f6f4; }
.result { white-space: pre-wrap; overflow-wrap: anywhere; line-height: 1.65; }
.error { color: #9b4516; }
</style>
