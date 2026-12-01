<script setup>
import { onMounted, onBeforeUnmount, ref } from "vue";
import { drawSourcePage, openSourcePdf } from "./report-source.js";

const props = defineProps({ source: { type: Object, required: true }, api: { type: Function, required: true } });
defineEmits(["close"]);
const dialog = ref(null), pageContainer = ref(null), photo = ref(""), page = ref(1), total = ref(0);
const loading = ref(true), error = ref(""), zoom = ref(false);
const controller = new AbortController();
let documentHandle;
async function displayPage(number) {
  loading.value = true;
  error.value = "";
  try {
    const canvas = await drawSourcePage(documentHandle.pdf, number, 2000, controller.signal);
    controller.signal.throwIfAborted();
    canvas.setAttribute("aria-label", "PDF 第 " + number + " 页");
    pageContainer.value.replaceChildren(canvas);
    pageContainer.value.scrollTo(0, 0);
    page.value = number;
  } catch (e) {
    if (!controller.signal.aborted) error.value = "无法显示这一页：" + e.message;
  } finally {
    if (!controller.signal.aborted) loading.value = false;
  }
}
onMounted(async () => {
  dialog.value.showModal();
  try {
    const file = props.source.file || await props.api("/api/report/source?id=" + props.source.id,
      { signal: controller.signal }, "blob");
    controller.signal.throwIfAborted();
    if (props.source.mimeType === "application/pdf") {
      documentHandle = await openSourcePdf(file, controller.signal);
      total.value = documentHandle.pdf.numPages;
      await displayPage(1);
    } else {
      photo.value = URL.createObjectURL(file);
      loading.value = false;
    }
  } catch (e) {
    if (!controller.signal.aborted) {
      error.value = "无法打开来源文件：" + e.message;
      loading.value = false;
    }
  }
});
onBeforeUnmount(() => {
  documentHandle?.close();
  controller.abort();
  if (photo.value) URL.revokeObjectURL(photo.value);
});
</script>
<template>
  <dialog ref="dialog" class="source-viewer" aria-labelledby="source-view-title" @close="$emit('close')">
    <div class="viewer-heading">
      <h2 id="source-view-title">{{ source.name }}</h2>
      <button type="button" class="quiet" autofocus @click="dialog.close()">关闭</button>
    </div>
    <div class="viewer-controls">
      <template v-if="total">
        <button type="button" class="quiet" :disabled="loading || page <= 1" @click="displayPage(page - 1)">上一页</button>
        <span aria-live="polite">第 {{ page }} / {{ total }} 页</span>
        <button type="button" class="quiet" :disabled="loading || page >= total" @click="displayPage(page + 1)">下一页</button>
      </template>
      <button v-if="photo || total" type="button" class="quiet" :aria-pressed="zoom" @click="zoom = !zoom">{{ zoom ? '适应宽度' : '放大查看' }}</button>
    </div>
    <p v-if="loading" role="status">正在读取原件…</p>
    <p v-if="error" role="alert">{{ error }}</p>
    <div ref="pageContainer" class="source-page" :class="{ zoom }">
      <img v-if="photo" :src="photo" :alt="source.name" @error="error = '无法显示这张照片。'" />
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
