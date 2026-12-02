<script setup>
import { computed, onMounted, onBeforeUnmount, ref } from 'vue'

const props = defineProps({ state: Object, kind: { type: String, default: 'import' } })
const started = Date.now()
const now = ref(started)
const seconds = computed(() => Math.floor((now.value - started) / 1000))
const label = computed(() => {
  if (props.kind === 'summary') return '正在生成摘要'
  if (props.kind === 'trend') {
    if (!props.state) return '正在准备趋势分析'
    return props.state.phase === 'output' ? '模型正在输出分析' : '等待模型输出'
  }
  if (!props.state) return '正在识别，等待结果'
  if (props.state.phase === 'parsing') return 'DeepSeek 正在接收并解析 PDF'
  const phase = { waiting: '等待模型输出', output: '模型正在输出', compare: '正在核对结果' }[props.state.phase] || '处理中'
  if (props.state.parallel) return '前两轮并行识别 · ' + phase
  return props.state.round ? (props.state.round === 3 ? '第 3 轮复核' : '第 ' + props.state.round + ' 轮识别') + ' · ' + phase : phase
})
let timer
onMounted(() => { timer = setInterval(() => { now.value = Date.now() }, 1000) })
onBeforeUnmount(() => clearInterval(timer))
</script>

<template>
  <view class="ai-progress" :aria-label="kind === 'summary' ? '摘要生成进度' : kind === 'trend' ? '趋势分析进度' : '识别进度'">
    <view class="caption"><text class="phase">{{ label }}</text><text>已等待 {{ seconds }} 秒</text></view>
    <view class="track" role="progressbar" :aria-label="label"><view class="indicator"></view></view>
    <text v-if="state?.phase === 'output'" class="detail">已收到 {{ state.chunks ?? 1 }} 个输出片段</text>
  </view>
</template>

<style scoped>
.ai-progress { margin: 10px 0; color: #174e49; }
.caption { display: flex; justify-content: space-between; flex-wrap: wrap; gap: 4px 12px; font-size: 13px; }
.phase { font-weight: 700; }
.track { overflow: hidden; height: 8px; margin: 8px 0; border-radius: 4px; background: #d8e9e4; }
.indicator { width: 35%; height: 100%; background: #267d72; animation: progress-slide 1.5s ease-in-out infinite alternate; }
.detail { font-size: 12px; }
@keyframes progress-slide { from { transform: translateX(0); } to { transform: translateX(185%); } }
</style>
