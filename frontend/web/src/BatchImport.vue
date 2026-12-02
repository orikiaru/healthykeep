<script setup>
import { reactive, ref, onBeforeUnmount } from "vue";
import RecognitionProgress from "./RecognitionProgress.vue";
import SourceViewer from "./SourceViewer.vue";
import { prepareReportFile } from "./report-compression.js";

const agreed = ref(false), started = ref(false);
const props = defineProps({ files: Array, provider: String, providers: Array, providerLabel: Function, api: Function });
const selectedProvider = ref(props.providers.includes(props.provider) ? props.provider : props.providers[0]);
const viewing = ref(null);
const emit = defineEmits(["resume", "back"]);
const rows = reactive(props.files.map(file => ({ file, source: null, draft: null, state: "ready", progress: null, error: "", controller: null })));
let active = true;
async function run(row) {
  if (row.state === "checking" || row.state === "preparing" || row.state === "uploading" || row.state === "recognizing") return;
  const controller = new AbortController();
  row.controller = controller;
  row.error = "";
  row.progress = null;
  try {
    if (row.attempted && row.source) {
      row.state = "checking";
      try {
        const draft = await props.api("/api/import/pending?id=" + row.source.id, {signal: controller.signal});
        controller.signal.throwIfAborted();
        if (!draft.metrics?.length) throw Error("待确认表单没有指标。");
        row.draft = draft; row.state = "done"; return;
      } catch (error) {
        if (error.status !== 404) throw error;
      }
    }
    row.state = "preparing";
    const prepared = await prepareReportFile(row.file, {signal: controller.signal});
    controller.signal.throwIfAborted();
    row.uploadSize = prepared.size;
    if (!row.source) {
      row.state = "uploading";
      const saved = await props.api("/api/report/source?name=" + encodeURIComponent(row.file.name), {
        method: "POST", headers: {"Content-Type": row.file.type}, body: row.file, signal: controller.signal,
      });
      controller.signal.throwIfAborted();
      if (!Number.isSafeInteger(Number(saved.sourceId)) || Number(saved.sourceId) <= 0) throw Error("来源保存失败，请重试。");
      row.source = {id: Number(saved.sourceId), name: row.file.name, mimeType: row.file.type, hasThumbnail: saved.hasThumbnail};
    }
    row.state = "recognizing";
    const query = new URLSearchParams({provider: selectedProvider.value, consent: "true", id: String(row.source.id)});
    row.attempted = true;
    const draft = await props.api("/api/import/draft?" + query, {
      method: "POST", headers: {"Content-Type": row.file.type, Accept: "text/event-stream"}, body: prepared === row.file ? undefined : prepared, signal: controller.signal,
    }, state => {
      if (active && !controller.signal.aborted) row.progress = {...state, received: performance.now()};
    });
    if (!draft.metrics?.length) throw Error("文件中未识别到指标，可返回手动录入。");
    if (!controller.signal.aborted) { row.draft = draft; row.state = "done"; }
  } catch (error) {
    if (!controller.signal.aborted) { row.error = error.message; row.state = "failed"; }
  } finally {
    if (row.controller === controller) row.controller = null;
    pump();
  }
}
function pump() {
  if (!active) return;
  let available = 1 - rows.filter(row => row.state === "checking" || row.state === "preparing" || row.state === "uploading" || row.state === "recognizing").length;
  for (const row of rows) {
    if (available <= 0) break;
    if (row.state === "queued") { available--; void run(row); }
  }
}
function start() {
  started.value = true;
  rows.filter(row => row.state === "ready").forEach(row => { row.state = "queued"; });
  pump();
}
function resolve(id) {
  const row = rows.find(item => item.source?.id === id);
  if (row) { row.state = "resolved"; row.draft = null; }
}
defineExpose({resolve});
function retry(row) { row.state = "queued"; pump(); }
onBeforeUnmount(() => { active = false; rows.forEach(row => row.controller?.abort()); });
</script>
<template>
  <section class="batch-import">
    <p>每份 PDF 单独保存原件并识别；依次处理每份文件，常规报告尽量压缩至 100 KB 后发送。返回后已提交的识别会在后台继续，尚未开始的文件需要重新选择。</p>
    <label>识别模型<select v-model="selectedProvider" :disabled="started" @change="agreed = false"><option v-for="name in providers" :key="name" :value="name">{{ providerLabel(name) }}</option></select></label>
    <label><input v-model="agreed" type="checkbox" :disabled="started" />同意将所选 PDF 发送给 {{ providerLabel(selectedProvider) }}</label>
    <button type="button" :disabled="!agreed || !rows.some(row => row.state === 'ready')" @click="start">开始批量识别</button>
    <div v-for="(row, index) in rows" :key="index" class="batch-row">
      <strong>{{ row.file.name }}</strong> · 原件 {{ (row.file.size / 1024).toFixed(1) }} KB <template v-if="row.uploadSize"> · 发送 {{ (row.uploadSize / 1024).toFixed(1) }} KB</template>
      <button type="button" class="quiet" @click="viewing = {name: row.file.name, mimeType: row.file.type, file: row.file}">查看原件</button>
      <p v-if="row.state === 'ready' || row.state === 'queued'">等待开始</p>
      <p v-else-if="row.state === 'checking'" role="status">正在检查待确认表单…</p>
      <p v-else-if="row.state === 'resolved'">已处理</p>
      <p v-else-if="row.state === 'preparing'" role="status">正在准备文件…</p>
      <p v-else-if="row.state === 'uploading'" role="status">正在上传原件…</p>
      <RecognitionProgress v-else-if="row.state === 'recognizing'" :state="row.progress" />
      <p v-else-if="row.state === 'done'">识别完成，待确认</p>
      <p v-else role="alert">识别失败：{{ row.error }}</p>
      <button v-if="row.state === 'failed'" type="button" :disabled="!agreed" @click="retry(row)">重试此文件</button>
      <button v-if="row.state === 'done'" type="button" @click="emit('resume', row.source, row.draft)">核对表单</button>
    </div>
    <button type="button" class="quiet" @click="emit('back')">返回档案</button>
    <SourceViewer v-if="viewing" :source="viewing" :api="api" @close="viewing = null" />
  </section>
</template>
<style scoped>
.batch-row { margin: 1rem 0; padding: 1rem; border: 1px solid #c5d9ce; }
</style>
