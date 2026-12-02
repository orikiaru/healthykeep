<script setup>
import { computed, onBeforeUnmount, reactive, ref, watch } from "vue";
import RecognitionProgress from "./RecognitionProgress.vue";
import { createAnalysisHistory } from "../../client/src/services/analysis-history.js";

const props = defineProps({ reports: Array, providers: Array, providerLabel: Function, api: Function });
const emit = defineEmits(["generated"]);
const chosen = ref("");
const provider = computed(() => props.providers.includes(chosen.value) ? chosen.value : props.providers[0]);
const state = reactive({});
const actions = createAnalysisHistory(state, {
  path: "/api/summary",
  request: (path, body) => body === undefined ? props.api(path) : props.api(path, {
    method: "POST", headers: {"Content-Type":"application/json"}, body: JSON.stringify(body),
  }),
  onGenerated: () => emit("generated"),
});
watch([provider, () => props.reports], ([name, reports]) => {
  actions.select(name && reports.length >= 2 ? {provider:name} : null);
}, {immediate:true});
onBeforeUnmount(() => actions.select(null));

function analyze() {
  const regenerate = Boolean(state.historyId);
  return actions.generate(regenerate, () => window.confirm(
    (regenerate ? "原摘要将保留在历史记录中。" : "") +
    "将向 " + props.providerLabel(provider.value) + " 发送最近两次体检日期、指标值、单位和参考范围。请确认已获档案本人同意。",
  ));
}
</script>

<template>
  <section class="comparison-summary" aria-label="最近两次体检摘要">
    <h2>最近两次体检摘要</h2>
    <p>{{ reports[1].day }} 至 {{ reports[0].day }}</p>
    <div class="controls">
      <label>摘要模型
        <select :value="provider" :disabled="state.pending === 'generate'" @change="chosen = $event.target.value">
          <option v-for="name in providers" :key="name" :value="name">{{ providerLabel(name) }}</option>
        </select>
      </label>
      <template v-if="state.checked">
        <button v-if="state.historyId" type="button" class="quiet" :disabled="!!state.pending" @click="actions.view()">查看历史摘要</button>
        <button type="button" :disabled="!!state.pending" @click="analyze">{{ state.historyId ? "重新生成摘要" : "生成摘要" }}</button>
      </template>
      <button v-else-if="state.error" type="button" class="quiet" @click="actions.check()">重试查询历史摘要</button>
    </div>
    <RecognitionProgress v-if="state.pending === 'generate'" summary />
    <p v-else-if="state.pending === 'check' || state.pending === 'view'" role="status">{{ state.pending === "check" ? "正在查询历史摘要…" : "正在读取历史摘要…" }}</p>
    <p v-if="state.error" role="alert">{{ state.error }}</p>
    <p v-if="state.summary" class="body">{{ state.summary }}</p>
  </section>
</template>

<style scoped>
.comparison-summary { margin-top: 1rem; padding: 1rem; border: 1px solid #d4dfda; background: #fff; }
h2 { margin: 0; font-size: 1.15rem; }
.controls { display: flex; align-items: center; flex-wrap: wrap; gap: .5rem; }
.body { white-space: pre-wrap; }
@media print { .comparison-summary { display: none; } }
</style>
