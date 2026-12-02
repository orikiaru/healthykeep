<script setup>
import {computed, nextTick, onMounted, onBeforeUnmount, ref, watch} from "vue";
import {readRecord} from "./read-record.js";
const props = defineProps({api: Function, revision: Number, active: Boolean});
const emit = defineEmits(["count", "back"]);
const entries = ref([]), busy = ref(false), listError = ref("");
const selected = ref(null), answer = ref(""), detailError = ref(""), reading = ref(false);
const scopes = {metric:"当前指标历史",source:"所选导入文件",report:"所选日期整份报告",comparison:"报告对比"};
const paragraphs = computed(() => answer.value.split(/\r?\n/).map(line => line.trim()).filter(Boolean).map(line => {
  const heading = line.match(/^#{1,6}\s+(.+)$/) || line.match(/^\*\*(.+?)\*\*[:：]?$/);
  const text = heading ? heading[1] : line.replace(/^[-*•]\s+/, "");
  return {tag:heading ? "h4" : "p", parts:text.split(/(\*\*.+?\*\*)/g)};
}));
let listRequest, detailRequest, timer;
function caption(entry) {
  if (!entry.createdAt) return entry.title;
  const date = new Date(entry.createdAt * 1000);
  const pad = value => String(value).padStart(2, "0");
  return date.getFullYear() + "年" + pad(date.getMonth()+1) + "月" + pad(date.getDate()) + "日 " +
    pad(date.getHours()) + "时" + pad(date.getMinutes()) + "分" + pad(date.getSeconds()) + "秒  " + entry.title;
}
async function load(background = false) {
  listRequest?.abort();
  const request = listRequest = new AbortController();
  busy.value = true;
  try {
    const rows = [];
    let cursor = "", more, total;
    do {
      const result = await readRecord(props.api,"/api/analysis/history" + cursor,request.signal);
      if (request.signal.aborted) return;
      if (!cursor && Number.isSafeInteger(result.total) && result.total >= 0) total = result.total;
      const page = result.entries || [];
      if (background === true && !cursor && total === entries.value.length && page[0]?.id === entries.value[0]?.id && !listError.value) return;
      rows.push(...page);
      more = result.hasMore;
      if (more && (!page.length || !page.at(-1).id || cursor === "?id=" + page.at(-1).id)) throw Error("历史记录分页无效，请重试。");
      if (more) cursor = "?id=" + page.at(-1).id;
    } while (more && props.active);
    entries.value = rows;
    emit("count", total ?? (more ? null : rows.length));
    listError.value = "";
  } catch (error) {
    if (!request.signal.aborted) { listError.value = error.message; emit("count", null); }
  } finally { if (request === listRequest) busy.value = false; }
}
async function show(entry) {
  detailRequest?.abort();
  const request = detailRequest = new AbortController();
  selected.value = entry; answer.value = detailError.value = ""; reading.value = true;
  nextTick(() => window.scrollTo(0, 0));
  try {
    const result = await readRecord(props.api,"/api/analysis/detail?id=" + entry.id,request.signal);
    if (!request.signal.aborted) answer.value = result.summary || "";
  } catch (error) { if (!request.signal.aborted) detailError.value = error.message; }
  finally { if (request === detailRequest) reading.value = false; }
}
function back() { detailRequest?.abort(); selected.value = null; }
function leave() { back(); emit("back"); }
onMounted(() => {
  load();
  timer = setInterval(() => { if (!document.hidden && !selected.value && !busy.value) load(true); },15000);
});
watch(() => props.revision, () => load());
watch(() => props.active, active => { if (!active) back(); load(); });
onBeforeUnmount(() => { clearInterval(timer); listRequest?.abort(); detailRequest?.abort(); });
</script>
<template>
  <section class="analysis-history">
    <button type="button" class="quiet back" @click="leave">← 返回档案</button>
    <h1>历史分析记录</h1>
    <div v-if="selected">
      <button type="button" class="quiet" @click="back">返回记录列表</button>
      <h3>{{ caption(selected) }}</h3>
      <small>{{ [selected.provider,scopes[selected.scope],selected.throughDay && '截至 ' + selected.throughDay].filter(Boolean).join(' · ') }}</small>
      <p v-if="selected.contextDay">关联日期 {{ selected.contextDay }}</p>
      <p v-if="detailError" role="alert">{{ detailError }} <button type="button" @click="show(selected)">重试</button></p>
      <p v-else-if="reading" role="status">正在读取分析…</p>
      <div v-else-if="paragraphs.length" class="analysis-answer">
        <component :is="paragraph.tag" v-for="(paragraph,index) in paragraphs" :key="index">
          <template v-for="(part,i) in paragraph.parts" :key="i"><strong v-if="i % 2">{{ part.slice(2,-2) }}</strong><template v-else>{{ part }}</template></template>
        </component>
      </div>
      <p v-else>这条记录没有分析正文。</p>
    </div>
    <template v-else>
      <p v-if="listError" role="alert">{{ listError }} <button type="button" @click="load">重新读取</button></p>
      <p v-else-if="busy" role="status">正在读取记录…</p>
      <p v-else-if="!entries.length">暂无分析记录。</p>
      <ul v-if="entries.length"><li v-for="entry in entries" :key="entry.id">
        <button type="button" class="quiet" @click="show(entry)">{{ caption(entry) }}
          <small>{{ [entry.provider, scopes[entry.scope]].filter(Boolean).join(' · ') }}</small>
        </button></li></ul>
    </template>
  </section>
</template>
<style scoped>
.analysis-history { background:white; border:1px solid #d4dfda; padding:1rem; }
.analysis-history ul { padding:0; list-style:none; }
.analysis-history li { border-bottom:1px solid #e1e9e5; }
.analysis-history li button { text-align:left; width:100%; padding:.75rem 0; }
.analysis-history small { display:block; color:#526960; }
.analysis-answer { white-space:pre-wrap; overflow-wrap:anywhere; line-height:1.65; }
@media print { .analysis-history { display:none; } }
</style>
