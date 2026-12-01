<script setup>
import { onMounted, onBeforeUnmount, ref } from "vue";

const props = defineProps({ source: { type: Object, required: true }, thumbnail: { type: Function, required: true } });
defineEmits(["open"]);
const button = ref(null), url = ref(""), failed = ref(false);
let observer, active = true;
async function load() {
  observer?.disconnect();
  try {
    const result = await props.thumbnail(props.source);
    if (active) url.value = result?.url || "";
  } catch {
    if (active) failed.value = true;
  }
}
onMounted(() => {
  if (!("IntersectionObserver" in window)) return load();
  observer = new IntersectionObserver(entries => {
    if (entries.some(entry => entry.isIntersecting)) load();
  }, { rootMargin: "160px" });
  observer.observe(button.value);
});
onBeforeUnmount(() => { active = false; observer?.disconnect(); });
</script>
<template>
  <button ref="button" type="button" class="source-thumbnail" @click="$emit('open')"
    :aria-label="'查看来源原件：' + source.name">
    <img v-if="url" :src="url" alt="" />
    <span v-else class="file-type">{{ source.mimeType === 'application/pdf' ? 'PDF' : '照片' }}</span>
    <span><strong>{{ source.name }}</strong><small>{{ failed ? '缩略图加载失败，查看原件' : '查看原件' }}</small></span>
  </button>
</template>
<style scoped>
.source-thumbnail { display: inline-flex; align-items: center; gap: 9px; min-width: 0; max-width: 100%; background: #f4f8f6; color: #285747; text-align: left; padding: 4px 10px 4px 4px; border: 1px solid #c5d4cb; }
.source-thumbnail img, .file-type { width: 52px; height: 52px; flex: none; border-radius: 2px; background: white; object-fit: contain; }
.file-type { display: grid; place-items: center; font-size: 12px; font-weight: 650; }
.source-thumbnail strong, .source-thumbnail small { display: block; overflow-wrap: anywhere; }
.source-thumbnail strong { font-size: 13px; }
.source-thumbnail small { font-size: 12px; margin-top: 3px; }
</style>
