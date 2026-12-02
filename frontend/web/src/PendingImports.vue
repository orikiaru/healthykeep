<script setup>
import {onMounted, onBeforeUnmount, ref, watch} from "vue";
import {readRecord} from "./read-record.js";
const props = defineProps({api: Function, active: Boolean});
const emit = defineEmits(["resume", "back", "count"]);
const sources = ref([]), listError = ref(""), detailError = ref(""), loadingId = ref(0), loaded = ref(false);
const controller = new AbortController();
let timer, listing = false, detailRequest;
async function refresh() {
  if (listing || loadingId.value) return;
  listing = true;
  try {
    const result = await readRecord(props.api,"/api/import/pending",controller.signal);
    if (controller.signal.aborted) return;
    sources.value = result.sources || [];
    emit("count", sources.value.length);
    loaded.value = true; listError.value = "";
    if (!sources.value.length) detailError.value = "";
  } catch (error) {
    if (!controller.signal.aborted) { listError.value = error.message; emit("count", null); }
  } finally { listing = false; }
}
async function resume(source) {
  detailRequest?.abort();
  const request = detailRequest = new AbortController();
  loadingId.value = source.id; detailError.value = "";
  try {
    const draft = await readRecord(props.api,"/api/import/pending?id=" + source.id,request.signal);
    if (!request.signal.aborted) emit("resume",source,draft);
  } catch (error) { if (!request.signal.aborted) detailError.value = error.message; }
  finally { if (request === detailRequest) loadingId.value = 0; }
}
onMounted(() => { refresh(); timer = setInterval(() => { if (!document.hidden) refresh(); },15000); });
watch(() => props.active, () => { detailRequest?.abort(); loadingId.value = 0; refresh(); });
onBeforeUnmount(() => { controller.abort(); detailRequest?.abort(); clearInterval(timer); });
</script>
<template>
  <section class="pending-imports">
    <button type="button" class="quiet back" @click="emit('back')">← 返回档案</button>
    <h1>待确认的 PDF 表单</h1>
    <p v-if="listError" role="alert">{{ listError }} <button type="button" class="quiet" @click="refresh">重新读取</button></p>
    <p v-if="detailError" role="alert">{{ detailError }}</p>
    <p v-if="!loaded && !listError" role="status">正在读取表单…</p>
    <p v-else-if="loaded && !sources.length && !listError">暂无待确认表单。</p>
    <div v-for="source in sources" :key="source.id"><span>{{ source.name }}</span>
      <button type="button" class="quiet" :disabled="!!loadingId" @click="resume(source)">核对表单</button>
    </div>
  </section>
</template>
<style scoped>
.pending-imports { padding:1rem; background:#f4faf7; border:1px solid #c5d9ce; }
.pending-imports div { display:flex; align-items:center; justify-content:space-between; gap:.5rem; }
@media print { .pending-imports { display:none; } }
</style>
