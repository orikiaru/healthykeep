<script setup>
import {onMounted, onBeforeUnmount, ref} from "vue";
import {readRecord} from "./read-record.js";
const props = defineProps({api: Function});
const emit = defineEmits(["resume"]);
const sources = ref([]), listError = ref(""), detailError = ref(""), loadingId = ref(0);
const controller = new AbortController();
let timer, listing = false;
async function refresh() {
  if (listing || loadingId.value) return;
  listing = true;
  try {
    const result = await readRecord(props.api,"/api/import/pending",controller.signal);
    if (controller.signal.aborted) return;
    sources.value = result.sources;
    listError.value = "";
    if (!sources.value.length) detailError.value = "";
  } catch (e) {
    if (!controller.signal.aborted) listError.value = e.message;
  } finally { listing = false; }
}
async function resume(source) {
  loadingId.value = source.id;
  detailError.value = "";
  try {
    const draft = await readRecord(props.api,"/api/import/pending?id=" + source.id,controller.signal);
    if (!controller.signal.aborted) emit("resume",source,draft);
  } catch (e) {
    if (!controller.signal.aborted) detailError.value = e.message;
  } finally { loadingId.value = 0; }
}
onMounted(() => { refresh(); timer = setInterval(refresh,15000); });
onBeforeUnmount(() => { controller.abort(); clearInterval(timer); });
</script>
<template>
  <section v-if="sources.length || listError || detailError" class="pending-imports">
    <h2>待确认的 PDF 表单<span v-if="sources.length">（{{ sources.length }}）</span></h2>
    <p v-if="listError" role="alert">{{ listError }} <button type="button" class="quiet" @click="refresh">重新读取</button></p>
    <p v-if="detailError" role="alert">{{ detailError }}</p>
    <div v-for="source in sources" :key="source.id"><span>{{ source.name }}</span>
      <button type="button" class="quiet" :disabled="!!loadingId" @click="resume(source)">核对表单</button>
    </div>
  </section>
</template>
<style scoped>
.pending-imports { margin-bottom:1rem; padding:1rem; background:#f4faf7; border:1px solid #c5d9ce; }
.pending-imports h2 { margin:0 0 .5rem; }
.pending-imports div { display:flex; align-items:center; justify-content:space-between; gap:.5rem; }
@media print { .pending-imports { display:none; } }
</style>
