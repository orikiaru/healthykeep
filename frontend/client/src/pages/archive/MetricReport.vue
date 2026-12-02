<script setup>
import { computed } from 'vue'
import { formatChange, formatMetric, groupComparisons, reportColumns, sexLabel } from './report-model.js'

defineOptions({ options: { styleIsolation: 'apply-shared' } })
const props = defineProps({
  member: { type: String, default: '' },
  selectedReport: { type: Object, default: null },
  detail: { type: Object, default: null },
  detailError: { type: String, default: '' },
})
defineEmits(['retry', 'trend'])
const sections = computed(() => groupComparisons(props.detail?.rows))
</script>

<template>
  <view class="report-paper">
    <view class="report-heading">
      <text class="eyebrow">HEALTH EXAMINATION REPORT</text>
      <view class="report-title">健康体检报告</view>
      <view class="report-meta">
        <text>{{ member }}</text>
        <template v-if="selectedReport">
          <text>{{ selectedReport.day }}</text>
          <text>体检人性别：{{ sexLabel(selectedReport.sex) }}</text>
          <text v-if="detail && detail.previousDay">对照日期 {{ detail.previousDay }}</text>
        </template>
      </view>
    </view>
    <view v-if="!selectedReport">还没有体检记录。</view>
    <template v-else-if="!detail">
      <view v-if="detailError" class="retry">
        <text>{{ detailError }}</text>
        <button class="client-quiet" @click="$emit('retry')">重试</button>
      </view>
      <text v-else>正在读取对比结果…</text>
      <view v-if="selectedReport.metrics && selectedReport.metrics.length" class="raw-list">
        <view class="metric-row" v-for="(metric, index) in selectedReport.metrics" :key="index">
          <text class="metric-cell first-cell">{{ metric.name }}</text>
          <text class="metric-cell">{{ formatMetric(metric) }}</text>
          <text class="metric-cell">{{ metric.reference || '—' }}</text>
        </view>
      </view>
    </template>
    <view v-for="section in sections" :key="section.name" class="report-section">
      <view class="section-title">【{{ section.name }}】</view>
      <scroll-view scroll-x class="table-scroll">
        <view class="metric-table">
          <view class="metric-row table-head">
            <text v-for="(title, index) in reportColumns" :key="title" class="metric-cell" :class="{ 'first-cell': index === 0 }">{{ title }}</text>
          </view>
          <view v-for="(row, index) in section.rows" :key="index" class="metric-row">
            <view class="metric-cell first-cell">
              <text>{{ row.name }}</text>
              <text v-if="row.current && row.current.name && row.current.name !== row.name" class="original-label">{{ row.current.name }}</text>
            </view>
            <text class="metric-cell" :class="{ flagged: row.flag }">{{ formatMetric(row.current) }}<text v-if="row.flag"> {{ row.flag }}</text></text>
            <text class="metric-cell">{{ formatMetric(row.previous) }}</text>
            <view class="metric-cell">
              <text>{{ formatChange(row) }}</text>
              <button v-if="row.current || row.previous" class="trend-link" @click="$emit('trend', row)">历史趋势</button>
            </view>
            <text class="metric-cell">{{ (row.current && row.current.reference) || '—' }}</text>
          </view>
        </view>
      </scroll-view>
    </view>
  </view>
</template>

<style scoped>
.report-paper { background: #fff; border: 1px solid #d4dfda; padding: clamp(16px, 4vw, 52px); color: #172925; }
.report-heading { border-top: 5px solid #21685d; border-bottom: 1px solid #acbcb6; padding: 22px 0 18px; margin-bottom: 18px; }
.eyebrow { color: #597168; letter-spacing: 1.4px; font-size: 11px; }
.report-title { font-size: clamp(26px, 4vw, 36px); font-weight: 700; margin: 7px 0 14px; }
.report-meta { display: flex; align-items: center; flex-wrap: wrap; gap: 7px 0; font-size: 14px; color: #476057; }
.report-meta text + text { margin-left: 9px; padding-left: 9px; border-left: 1px solid #acbcb6; }
.report-section { margin-top: 23px; }
.section-title { margin-bottom: 8px; font-size: 18px; font-weight: 700; }
.table-scroll { width: 100%; }
.metric-table { min-width: 400px; }
.metric-row { display: flex; border-bottom: 1px dashed #c2cac6; }
.metric-cell { flex: 1; min-width: 0; box-sizing: border-box; padding: 9px 7px; font-size: 14px; overflow-wrap: anywhere; }
.first-cell { flex: 1.2; }
.table-head { background: #eff2f1; border-bottom: 0; font-weight: 700; }
.original-label { display: block; margin-top: 4px; color: #597168; font-size: 12px; }
.flagged { color: #a04821; font-weight: 700; }
.trend-link { display: block; width: auto; margin: 3px 0 0; padding: 2px 0; text-align: left; line-height: 1.6; background: transparent; color: #21685d; font-size: 13px; }
.trend-link::after { border: 0; }
.retry { display: flex; align-items: center; flex-wrap: wrap; gap: 8px; color: #9b4516; }
.raw-list { margin-top: 12px; }
</style>
