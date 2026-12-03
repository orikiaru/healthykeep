<script setup>
import { useIntakePreview, readingLabel } from "../../services/intake-preview.js"
import { computed, onMounted, ref } from 'vue'
import { request } from '../../services/session.js'
import { sexOptions, sexLabel } from './report-model.js'

defineOptions({ options: { styleIsolation: 'apply-shared' } })
const props = defineProps({
  report: { type: Object, default: null },
  draft: { type: Object, default: null },
  source: { type: Object, default: null },
  removing: Boolean,
})
const emit = defineEmits(['back', 'saved', 'discard', 'preview'])
const initial = props.draft || props.report
const fields = [
  { key: 'name', label: '指标名称', hint: '如：体重' },
  { key: 'value', label: '原始结果', hint: '按报告填写' },
  { key: 'unit', label: '单位', hint: '如：kg' },
  { key: 'reference', label: '报告参考值', hint: '按报告填写' },
]
const now = new Date()
const today = [now.getFullYear(), String(now.getMonth() + 1).padStart(2, '0'), String(now.getDate()).padStart(2, '0')].join('-')
let nextKey = 0
function editableMetric(metric = {}) {
  return {
    key: ++nextKey, name: metric.name || '', value: metric.value ?? '', unit: metric.unit || '',
    reference: metric.reference || '', sourceId: props.source?.id || metric.sourceId || 0, sourcePage: metric.sourcePage || 0,
  }
}
const day = ref(initial?.day || today)
const sex = ref(initial?.sex || 'unknown')
const sexIndex = computed(() => Math.max(0, sexOptions.findIndex(option => option.value === sex.value)))
const metrics = ref(initial?.metrics?.length ? initial.metrics.map(editableMetric) : [editableMetric()])
const { result: intakePreview, error: previewError, loading: previewLoading, preview } = useIntakePreview(day, sex, metrics,
  data => request('/api/reports/preview', data, 'POST'))
onMounted(() => {
  if (props.draft) void preview()
})
const saving = ref(false)
const busy = computed(() => saving.value || props.removing)
const error = ref('')

async function save() {
  if (busy.value) return
  error.value = ''
  const rows = metrics.value.filter(metric => metric.name.trim()).map(metric => ({
    name: metric.name.trim(), value: String(metric.value).trim(), unit: metric.unit.trim(),
    reference: metric.reference.trim(), sourceId: metric.sourceId, sourcePage: metric.sourcePage,
  }))
  if (!props.report && !rows.length) {
    error.value = '请先填写至少一项指标的名称。'
    return
  }
  const data = { day: day.value, sex: sex.value, metrics: rows }
  if (props.draft && props.source?.id) data.confirmDraftIds = [props.source.id]
  let path = '/api/reports'
  if (props.report) {
    path += '?id=' + encodeURIComponent(props.report.id)
    data.revision = props.report.revision
    data.visibilityVersion = props.report.visibilityVersion
  }
  saving.value = true
  try {
    await request(path, data, props.report ? 'PUT' : 'POST')
    emit('saved', day.value)
  } catch (cause) {
    error.value = cause.message
  } finally {
    saving.value = false
  }
}
</script>

<template>
  <view class="form-card">
    <button class="client-quiet" :disabled="busy" @click="emit('back')">{{ draft ? '← 返回录入列表' : '← 返回档案' }}</button>
    <view class="form-title">{{ draft ? '核对识别表单' : report ? '编辑体检报告' : '录入体检报告' }}</view>
    <view v-if="source" class="source-detail">
      <text>来源：{{ source.name }}</text>
      <button class="client-quiet" @click="emit('preview')">查看原件</button>
    </view>
    <view class="form-row">
      <view class="field">
        <text>体检日期</text>
        <picker mode="date" :value="day" :end="today" :disabled="busy" @change="day = $event.detail.value">
          <view class="select-field">{{ day }}　⌄</view>
        </picker>
      </view>
      <view class="field">
        <text>体检人性别</text>
        <picker :range="sexOptions" range-key="label" :value="sexIndex" :disabled="busy" @change="sex = sexOptions[$event.detail.value].value">
          <view class="select-field">{{ sexLabel(sex) }}　⌄</view>
        </picker>
      </view>
    </view>
    <view v-if="!report">
      <button class="client-quiet" :disabled="busy || previewLoading" @click="preview">预览同日补录</button>
      <view v-if="previewError">{{ previewError }}</view>
      <view v-if="intakePreview">
        新增 {{ intakePreview.added }} 项 · 补全 {{ intakePreview.updated }} 项 · 重复 {{ intakePreview.ignored }} 项 · 待核对 {{ intakePreview.conflicts.length }} 项
        <view v-for="(item, index) in intakePreview.conflicts" :key="index" class="intake-conflict">
          <view>{{ item.reason }}</view>
          <view class="intake-readings">
            <view class="intake-reading">已有：{{ readingLabel(item.saved) }}</view>
            <view class="intake-reading">本次：{{ readingLabel(item.incoming) }}</view>
          </view>
        </view>
      </view>
    </view>
    <view v-for="(metric, index) in metrics" :key="metric.key" class="metric-block">
      <view class="block-head">
        <text class="block-title">指标 {{ index + 1 }}</text>
        <text v-if="source && metric.sourcePage">第 {{ metric.sourcePage }} 页</text>
        <button v-if="metrics.length > 1" class="client-quiet danger" :disabled="busy" @click="metrics.splice(index, 1)">移除这项</button>
      </view>
      <view class="fields">
        <label v-for="field in fields" :key="field.key" class="field">
          <text>{{ field.label }}</text>
          <input class="text-input" :value="metric[field.key]" :placeholder="field.hint" :maxlength="80" :disabled="busy" @input="metric[field.key] = $event.detail.value" />
        </label>
      </view>
    </view>
    <button v-if="metrics.length < 250" class="client-quiet" :disabled="busy" @click="metrics.push(editableMetric())">＋ 添加指标</button>
    <view v-if="error" class="form-error">{{ error }}</view>
    <view class="form-actions">
      <button class="client-primary" :disabled="busy" :loading="busy" @click="save">保存报告</button>
      <button class="client-quiet" :disabled="busy" @click="emit('back')">取消</button>
      <button v-if="draft" class="client-quiet danger" :disabled="busy" @click="emit('discard')">删除这份待确认表单</button>
    </view>
  </view>
</template>

<style scoped>
.intake-conflict { margin: 10px 0; padding: 10px 12px; border-left: 3px solid #ad602e; background: #fcf7f1; }
.intake-readings { display: flex; flex-wrap: wrap; gap: 8px 16px; margin-top: 6px; }
.intake-reading { flex: 1 1 140px; overflow-wrap: anywhere; }
.form-card { padding: clamp(18px, 4vw, 40px); background: #fff; border: 1px solid #d4dfda; }
.form-title { margin: 18px 0 22px; color: #172925; font-size: 28px; font-weight: 700; }
.form-row, .fields, .form-actions, .block-head { display: flex; flex-wrap: wrap; gap: 12px; }
.form-row { margin-bottom: 18px; }
.field { display: flex; flex-direction: column; gap: 5px; color: #335349; font-size: 14px; min-width: 0; }
.fields > .field { flex: 1 1 140px; }
.select-field, .text-input { box-sizing: border-box; min-height: 39px; padding: 8px 10px; border: 1px solid #acbcb6; border-radius: 4px; color: #172925; background: #fff; }
.select-field { display: flex; align-items: center; }
.text-input { width: 100%; height: 39px; }
.metric-block { margin: 14px 0; padding: 14px; border: 1px solid #d4dfda; border-radius: 6px; }
.block-head { align-items: center; justify-content: space-between; margin-bottom: 8px; }
.block-title { color: #21685d; font-weight: 700; }
.form-actions { align-items: center; border-top: 1px solid #d4dfda; margin-top: 16px; padding-top: 16px; }
.danger, .form-error { color: #a04821; }
.source-detail { display: flex; align-items: center; flex-wrap: wrap; gap: 6px; margin-bottom: 12px; overflow-wrap: anywhere; }
.form-error { margin-top: 12px; }
</style>
