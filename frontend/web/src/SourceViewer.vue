<script setup>
import { onMounted, onBeforeUnmount, ref } from "vue";
import { drawSourcePage, openSourcePdf } from "./report-source.js";

const props = defineProps({ source: { type: Object, required: true }, api: { type: Function, required: true } });
defineEmits(["close"]);
const dialog = ref(null), pageContainer = ref(null), originalUrl = ref(""), page = ref(1), total = ref(0);
const loading = ref(true), error = ref(""), zoom = ref(false);
const controller = new AbortController();
const split = props.source.mimeType === "application/pdf" && !props.source.file && props.source.id > 0;
const recentPages = new Map();
const sourcePage = ref(split ? Number(props.source.sourcePage || 1) : 0);
async function browsePage(number) {
  documentHandle?.close();
  documentHandle = null;
  preview = null;
  total.value = 0;
  pageContainer.value.replaceChildren();
  sourcePage.value = number;
  await openOriginal();
}
let documentHandle, original, preview;
async function downloadOriginal() {
  loading.value = true;
  error.value = "";
  stage.value = "正在下载完整原件…";
  try {
    original = original || await props.api("/api/report/source?id=" + props.source.id, {signal:controller.signal}, "blob");
    controller.signal.throwIfAborted();
    originalUrl.value ||= URL.createObjectURL(original);
    const link = document.createElement("a");
    link.href = originalUrl.value;
    link.download = props.source.name;
    link.click();
  } catch (e) {
    if (!controller.signal.aborted) error.value = "原件下载失败：" + e.message;
  } finally {
    if (!controller.signal.aborted) loading.value = false;
  }
}
const stage = ref("正在下载原件…");
async function displayPage(number) {
  loading.value = true;
  error.value = "";
  try {
    const canvas = await drawSourcePage(documentHandle.pdf, number, 2000, controller.signal);
    controller.signal.throwIfAborted();
    canvas.setAttribute("aria-label", "PDF 第 " + (sourcePage.value || number) + " 页");
    pageContainer.value.replaceChildren(canvas);
    pageContainer.value.scrollTo(0, 0);
    page.value = number;
  } catch (e) {
    if (!controller.signal.aborted) error.value = "无法显示这一页：" + e.message;
  } finally {
    if (!controller.signal.aborted) loading.value = false;
  }
}
async function openOriginal() {
  loading.value = true;
  error.value = "";
  try {
    if (split) {
      stage.value = "正在下载第 " + sourcePage.value + " 页…";
      preview = recentPages.get(sourcePage.value) || await props.api("/api/report/source?id=" + props.source.id + "&page=" + sourcePage.value,
        {signal:controller.signal}, "blob");
      recentPages.delete(sourcePage.value);
      recentPages.set(sourcePage.value, preview);
      if (recentPages.size > 3) recentPages.delete(recentPages.keys().next().value);
    } else if (!original) {
      stage.value = "正在下载原件…";
      original = props.source.file || await props.api("/api/report/source?id=" + props.source.id,
        { signal: controller.signal }, "blob");
      controller.signal.throwIfAborted();
      originalUrl.value = URL.createObjectURL(original);
    }
    if (props.source.mimeType === "application/pdf") {
      stage.value = "正在加载 PDF 阅读器并渲染页面…";
      documentHandle = await openSourcePdf(preview || original, controller.signal);
      controller.signal.throwIfAborted();
      total.value = documentHandle.pdf.numPages;
      await displayPage(1);
    }
  } catch (e) {
    if (!controller.signal.aborted) {
      const reason = e.message === "Failed to fetch" ? "网络连接中断" : e.message;
      error.value = split ? "第 " + sourcePage.value + " 页预览失败：" + reason : originalUrl.value ? "原件已下载，PDF 预览失败：" + reason : "原件下载失败：" + reason;
    }
  } finally {
    if (!controller.signal.aborted) loading.value = false;
  }
}
onMounted(() => {
  dialog.value.showModal();
  openOriginal();
});
onBeforeUnmount(() => {
  documentHandle?.close();
  controller.abort();
  if (originalUrl.value) URL.revokeObjectURL(originalUrl.value);
});
</script>
<template>
  <dialog ref="dialog" class="source-viewer" aria-labelledby="source-view-title" @close="$emit('close')">
    <div class="viewer-heading">
      <h2 id="source-view-title">{{ source.name }}</h2>
      <button type="button" class="quiet" autofocus @click="dialog.close()">关闭</button>
    </div>
    <div class="viewer-controls">
      <a v-if="originalUrl" :href="originalUrl" :download="source.name">下载原件</a>
      <button v-else-if="sourcePage" type="button" class="quiet" :disabled="loading" @click="downloadOriginal">下载完整原件</button>
      <template v-if="split">
        <span v-if="'sourcePage' in source && !source.sourcePage">该指标未记录来源页码</span>
        <button type="button" class="quiet" :disabled="loading || sourcePage <= 1" @click="browsePage(sourcePage - 1)">上一页</button>
        <span aria-live="polite">第 {{ sourcePage }} 页</span>
        <button type="button" class="quiet" :disabled="loading || !total" @click="browsePage(sourcePage + 1)">下一页</button>
      </template>
      <span v-else-if="source.mimeType !== 'application/pdf'">来源第 1 页</span>
      <template v-if="total && !sourcePage">
        <button type="button" class="quiet" :disabled="loading || page <= 1" @click="displayPage(page - 1)">上一页</button>
        <span aria-live="polite">第 {{ page }} / {{ total }} 页</span>
        <button type="button" class="quiet" :disabled="loading || page >= total" @click="displayPage(page + 1)">下一页</button>
      </template>
      <button v-if="originalUrl || total" type="button" class="quiet" :aria-pressed="zoom" @click="zoom = !zoom">{{ zoom ? '适应宽度' : '放大查看' }}</button>
    </div>
    <p v-if="loading" role="status">{{ stage }}</p>
    <p v-if="error" role="alert">{{ error }} <button type="button" class="quiet" @click="documentHandle ? displayPage(page) : openOriginal()">重试</button></p>
    <div ref="pageContainer" class="source-page" :class="{ zoom }">
      <img v-if="originalUrl && source.mimeType !== 'application/pdf'" :src="originalUrl" :alt="source.name" @error="error = '无法显示这张照片。'" />
    </div>
  </dialog>
</template>
<style scoped>
.source-viewer { width: min(960px, calc(100vw - 20px)); max-height: 92dvh; padding: 18px; margin: auto; border: 1px solid #acbcb6; border-radius: 8px; color: #172925; }
.source-viewer::backdrop { background: #12271fc2; }
.viewer-heading, .viewer-controls { display: flex; align-items: center; flex-wrap: wrap; gap: 6px; }
.viewer-heading { justify-content: space-between; }
.viewer-heading h2 { margin: 0; flex: 1; overflow-wrap: anywhere; }
.viewer-controls { font-size: 14px; }
.source-page { max-height: 68dvh; overflow: auto; background: #edf1ef; }
.source-page :deep(canvas), .source-page img { display: block; max-width: 100%; height: auto; margin: 0 auto; }
.source-page.zoom :deep(canvas), .source-page.zoom img { max-width: none; }
</style>
