<script setup>
import { ref, computed, onMounted, onBeforeUnmount } from "vue";

const props = defineProps({state: Object, trend: Boolean, summary: Boolean});
const panel = ref(null);
const started = performance.now();
const now = ref(started);
const seconds = computed(() => Math.floor((now.value - started) / 1000));
const age = computed(() => Math.max(0, Math.floor((now.value - (props.state?.received ?? started)) / 1000)));
const label = computed(() => {
  if (props.summary) return "正在生成摘要";
  if (props.trend) {
    if (!props.state) return "正在准备趋势分析";
    return props.state.phase === "output" ? "模型正在输出分析" : "等待模型输出";
  }
  if (!props.state) return "正在连接识别服务";
  if (props.state.phase === "parsing") return "DeepSeek 正在接收并解析 PDF";
  let round = "第 " + props.state.round + " 轮识别";
  if (props.state.parallel) round = "前两轮并行识别";
  if (props.state.round === 3) round = "第 3 轮复核";
  return round + " · " + ({waiting: "等待模型输出", output: "模型正在输出", compare: "正在核对结果"}[props.state.phase] || "处理中");
});
let timer;
onMounted(() => {
  panel.value?.scrollIntoView({ block: "nearest", inline: "nearest" });
  timer = window.setInterval(() => {
    now.value = performance.now();
  }, 1000);
});
onBeforeUnmount(() => window.clearInterval(timer));
</script>

<template>
  <div ref="panel" class="recognition-progress">
    <div class="caption">
      <strong role="status">{{ label }}</strong>
      <span role="timer">已等待 {{ seconds }} 秒</span>
    </div>
    <progress :aria-label="summary ? '摘要生成进度' : trend ? '趋势分析进度' : '正在等待比对结果'"></progress>
    <small v-if="state?.phase === 'output'">{{ trend ? "已收到" : "本轮已收到" }} {{ state.chunks ?? 1 }} 个输出片段 · 距最近一次模型输出 {{ age }} 秒</small>
    <small v-else-if="state?.phase === 'waiting'">{{ trend ? "已等待" : "本轮已等待" }} {{ age }} 秒</small>
    <small v-else-if="!trend && !summary">两轮独立解析后比对，有分歧时再复核。</small>
  </div>
</template>

<style scoped>
.recognition-progress { margin-top: 1rem; color: #174e49; }
.caption { display: flex; justify-content: space-between; flex-wrap: wrap; gap: .25rem 1rem; }
.caption span { font-variant-numeric: tabular-nums; }
progress { display: block; width: 100%; height: .65rem; margin: .5rem 0; accent-color: #267d72; }
</style>
