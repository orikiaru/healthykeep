<script setup>
import {onMounted, onBeforeUnmount, reactive, ref, watch} from "vue";
import {readRecord} from "./read-record.js";
const props = defineProps({api: Function, revision: Number, active: Boolean});
const emit = defineEmits(["count", "back"]);
const entries = ref([]), busy = ref(false), listError = ref("");
const bodies = reactive(new Map());
const scopes = {metric:"当前指标历史",source:"所选导入文件",report:"所选日期整份报告",comparison:"报告对比"};
function paragraphs(answer) {
  return answer.split(/\r?\n/).map(line => line.trim()).filter(Boolean).map(line => {
    const heading = line.match(/^#{1,6}\s+(.+)$/) || line.match(/^\*\*(.+?)\*\*[:：]?$/);
    const text = heading ? heading[1] : line.replace(/^[-*•]\s+/, "");
    return {tag:heading ? "h3" : "p", parts:text.split(/(\*\*.+?\*\*)/g)};
  });
}
let scope, timer;
function caption(entry) {
  if (!entry.createdAt) return entry.title;
  const date = new Date(entry.createdAt * 1000);
  const pad = value => String(value).padStart(2, "0");
  return date.getFullYear() + "年" + pad(date.getMonth()+1) + "月" + pad(date.getDate()) + "日 " +
    pad(date.getHours()) + "时" + pad(date.getMinutes()) + "分" + pad(date.getSeconds()) + "秒  " + entry.title;
}
async function readBody(id, signal) {
  if (signal.aborted || bodies.get(id)?.loading) return;
  bodies.set(id, {loading:true});
  try {
    const result = await readRecord(props.api,"/api/analysis/detail?id=" + encodeURIComponent(id),signal);
    if (!signal.aborted) bodies.set(id, {paragraphs:paragraphs(result.summary || "")});
  } catch (error) {
    if (!signal.aborted) bodies.set(id, {error:error.message});
  }
}
async function readPageBodies(page, signal) {
  const unread = page.filter(entry => !bodies.has(entry.id)).values();
  async function worker() {
    for (const entry of unread) {
      if (signal.aborted) break;
      await readBody(entry.id, signal);
    }
  }
  await Promise.all(Array.from({length:Math.min(4, page.length)}, worker));
}
async function load(background = false) {
  if (busy.value) return;
  const signal = scope.signal;
  busy.value = true;
  try {
    const seen = new Set();
    let cursor = "";
    do {
      const result = await readRecord(props.api,"/api/analysis/history" + cursor,signal);
      if (signal.aborted) return;
      const page = result.entries || [];
      if (!cursor) {
        const total = Number.isSafeInteger(result.total) ? result.total : (result.hasMore ? null : page.length);
        emit("count", total);
        if (!props.active || (background && !listError.value && total === entries.value.length && page[0]?.id === entries.value[0]?.id)) return;
        entries.value = [];
      }
      for (const entry of page) {
        if (!entry.id || seen.has(entry.id)) throw Error("历史记录列表有重复或缺少编号，请重试。");
        seen.add(entry.id);
      }
      entries.value.push(...page);
      await readPageBodies(page, signal);
      if (signal.aborted) return;
      if (!result.hasMore) break;
      if (!page.length) throw Error("历史记录未读完，请重试。");
      cursor = "?id=" + encodeURIComponent(page.at(-1).id);
    } while (true);
    for (const id of bodies.keys()) if (!seen.has(id)) bodies.delete(id);
    listError.value = "";
  } catch (error) {
    if (!signal.aborted) { listError.value = error.message; emit("count", null); }
  } finally { if (!signal.aborted) busy.value = false; }
}
watch([() => props.active, () => props.revision], () => {
  scope?.abort();
  scope = new AbortController();
  entries.value = [];
  bodies.clear();
  listError.value = "";
  busy.value = false;
  load();
}, {immediate:true});
onMounted(() => {
  timer = setInterval(() => { if (!document.hidden) load(true); },15000);
});
onBeforeUnmount(() => { clearInterval(timer); scope.abort(); });
</script>
<template>
  <section class="analysis-history">
    <button type="button" class="quiet back" @click="emit('back')">← 返回档案</button>
    <h1>历史分析记录</h1>
    <p v-if="listError" role="alert">{{ listError }} <button type="button" @click="load()">重新读取</button></p>
    <p v-else-if="busy && !entries.length" role="status">正在读取记录…</p>
    <p v-else-if="!entries.length">暂无分析记录。</p>
    <section v-for="entry in entries" :key="entry.id" class="history-entry" :aria-labelledby="'history-title-' + entry.id">
      <h2 :id="'history-title-' + entry.id">{{ caption(entry) }}</h2>
      <small>{{ [entry.provider,scopes[entry.scope],entry.throughDay && '截至 ' + entry.throughDay].filter(Boolean).join(' · ') }}</small>
      <p v-if="entry.contextDay">关联日期 {{ entry.contextDay }}</p>
      <p v-if="bodies.get(entry.id)?.error" role="alert">{{ bodies.get(entry.id).error }} <button type="button" @click="readBody(entry.id, scope.signal)">重试</button></p>
      <p v-else-if="!bodies.get(entry.id)?.paragraphs">正在读取分析…</p>
      <div v-else-if="bodies.get(entry.id).paragraphs.length" class="analysis-answer">
        <component :is="paragraph.tag" v-for="(paragraph,index) in bodies.get(entry.id).paragraphs" :key="index">
          <template v-for="(part,i) in paragraph.parts" :key="i"><strong v-if="i % 2">{{ part.slice(2,-2) }}</strong><template v-else>{{ part }}</template></template>
        </component>
      </div>
      <p v-else>这条记录没有分析正文。</p>
    </section>
  </section>
</template>
<style scoped>
.analysis-history { background:white; border:1px solid #d4dfda; padding:1rem; }
.history-entry { padding:1rem 0; border-top:1px solid #d4dfda; overflow-wrap:anywhere; }
.history-entry h2 { margin:0 0 .35rem; }
.analysis-history small { display:block; color:#526960; }
.analysis-answer { white-space:pre-wrap; overflow-wrap:anywhere; line-height:1.65; }
@media print { .analysis-history { display:none; } }
</style>
