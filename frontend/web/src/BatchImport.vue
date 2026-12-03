<script setup>
import { computed, reactive, ref, watch, onBeforeUnmount } from "vue";
import RecognitionProgress from "./RecognitionProgress.vue";
import { prepareReportFile } from "./report-compression.js";
import { checkedSourceFile, sourceFileTypes, storeReportSource } from "./report-source.js";
import { queueRow, recognizeRow, runAvailable } from "../../client/src/pages/import/import-queue.js";
import { maxReportFiles, providersForFiles } from "../../client/src/services/report-files-types.js";

const props = defineProps({ files: Array, provider: String, fileRoutes: Object, providerLabel: Function, api: Function, concurrency: Number });
const emit = defineEmits(["resume", "back", "preview"]);
const agreed = ref(false), started = ref(false), selectionError = ref("");
const selectedProvider = ref(props.provider);
let nextKey = 0;
let active = true;
const rows = reactive(props.files.map(({ file, imaging }) => queueRow(file, ++nextKey, imaging)));
const providers = computed(() => providersForFiles(props.fileRoutes, rows.map(row => row.file.type)));
watch(providers, routes => {
  if (!routes.includes(selectedProvider.value)) {
    agreed.value = false;
    selectedProvider.value = routes[0] || "";
  }
}, {immediate:true});

function append(event) {
  if (started.value) return;
  const picked = Array.from(event.target.files);
  event.target.value = "";
  if (!picked.length) return;
  try {
    if (rows.length + picked.length > maxReportFiles) throw Error("每批最多添加 " + maxReportFiles + " 份文件。");
    const files = picked.map(checkedSourceFile);
    rows.push(...files.map(file => queueRow(file, ++nextKey)));
    agreed.value = false;
    selectionError.value = "";
  } catch (error) { selectionError.value = error.message; }
}
async function run(row) {
  const controller = new AbortController();
  const signal = controller.signal;
  row.controller = controller;
  try {
    await recognizeRow(row, {
      provider: selectedProvider.value,
      alive: () => active && !signal.aborted && row.state !== "resolved",
      pending: id => props.api("/api/import/pending?id=" + id, {signal}),
      prepare: (file, options) => prepareReportFile(file, {signal, preserveDetail: options.imaging}),
      upload: file => storeReportSource(props.api, file, signal),
      recognize: ({ file, source, prepared, provider, onProgress }) => {
        const query = new URLSearchParams({ provider, consent: "true", id: String(source.id) });
        return props.api("/api/import/draft?" + query, {
          method: "POST", headers: {"Content-Type": prepared.type, Accept: "text/event-stream"},
          body: file === prepared ? undefined : prepared, signal,
        }, state => onProgress({...state, received: performance.now()}));
      },
      wait: ms => new Promise(resolve => setTimeout(resolve, ms)),
    });
  } catch (error) {
    if (!signal.aborted) { row.error = error.message; row.state = "failed"; }
  } finally {
    row.controller = null;
    row.active = false;
    pump();
  }
}
function pump() {
  if (active && agreed.value) runAvailable(rows, props.concurrency, run);
}
function start() {
  if (started.value || !agreed.value || !providers.value.includes(selectedProvider.value)) return;
  started.value = true;
  rows.forEach(row => { if (row.state === "ready") row.state = "queued"; });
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
    <p>已选 {{ rows.length }} / {{ maxReportFiles }} 份，最多同时识别 {{ concurrency }} 份。每份照片或 PDF 单独保存原件，核对后录入。离开后可从待确认表单继续核对，尚未提交的文件需要重新选择。</p>
    <label v-if="!started">追加照片或 PDF<input type="file" :accept="sourceFileTypes" multiple :disabled="rows.length >= maxReportFiles" @change="append" /></label>
    <p v-if="selectionError" role="alert">{{ selectionError }}</p>
    <template v-if="providers.length">
      <label>识别模型<select v-model="selectedProvider" :disabled="started" @change="agreed = false"><option v-for="name in providers" :key="name" :value="name">{{ providerLabel(name) }}</option></select></label>
      <label><input v-model="agreed" type="checkbox" :disabled="started" />文件可能包含姓名等个人信息。同意将所选文件发送给 {{ providerLabel(selectedProvider) }}</label>
    </template>
    <p v-else role="status">当前可在本机查看原件。配置支持文件的模型线路后即可识别。</p>
    <button type="button" :disabled="!providers.length || !agreed || !rows.some(row => row.state === 'ready')" @click="start">开始批量识别</button>
    <div v-for="(row, index) in rows" :key="row.key" class="batch-row">
      <strong>{{ row.file.name }}</strong> · 原件 {{ (row.file.size / 1024).toFixed(1) }} KB <template v-if="row.sendSize"> · 发送 {{ (row.sendSize / 1024).toFixed(1) }} KB</template>
      <label v-if="row.file.type.startsWith('image/')"><input v-model="row.imaging" type="checkbox" :disabled="started" @change="agreed = false" />CT / 核磁影像，保留原图</label>
      <button type="button" class="quiet" @click="emit('preview', row.file)">查看原件</button>
      <button v-if="!started" type="button" class="quiet" @click="rows.splice(index, 1); agreed = false; selectionError = ''">移除</button>
      <p v-if="row.state === 'ready' || row.state === 'queued'">等待开始</p>
      <p v-else-if="row.state === 'checking'" role="status">正在检查待确认表单…</p>
      <p v-else-if="row.state === 'skipped'">已跳过重复 PDF</p>
      <p v-else-if="row.state === 'resolved'">已处理</p>
      <p v-else-if="row.state === 'preparing'" role="status">正在准备文件…</p>
      <p v-else-if="row.state === 'uploading'" role="status">正在上传原件…</p>
      <p v-else-if="row.state === 'waiting'" role="status">正在等待可用识别名额…</p>
      <RecognitionProgress v-else-if="row.state === 'recognizing'" :state="row.progress" />
      <p v-else-if="row.state === 'done'">识别完成，待确认</p>
      <p v-else role="alert">识别失败：{{ row.error }}</p>
      <button v-if="row.state === 'failed'" type="button" :disabled="!agreed" @click="retry(row)">重试此文件</button>
      <button v-if="row.state === 'done'" type="button" @click="emit('resume', row.source, row.draft)">核对表单</button>
    </div>
    <button type="button" class="quiet" @click="emit('back')">返回档案</button>
  </section>
</template>
<style scoped>
.batch-row { margin: 1rem 0; padding: 1rem; border: 1px solid #c5d9ce; }
</style>
