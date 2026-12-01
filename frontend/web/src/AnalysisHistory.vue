<script setup>
import {computed, onMounted, onBeforeUnmount, ref, watch} from "vue";

import {readRecord} from "./read-record.js";
const props = defineProps({api: Function, revision: Number});
const entries = ref([]), hasMore = ref(false), busy = ref(false), listError = ref("");
const selected = ref(null), answer = ref(""), detailError = ref("");
const scopes = {metric:"当前指标历史",source:"所选导入文件",report:"所选日期整份报告",comparison:"报告对比"};
const loaded = ref(false), reading = ref(false), position = ref(0);
const items = computed(() => {
  const rows = [];
  let heading = "";
  for (const line of answer.value.split(/\r?\n/).map(line => line.trim()).filter(Boolean)) {
    const title = line.match(/^#{1,6}\s+(.+)$/) || line.match(/^\*\*(.+?)\*\*[:：]?$/);
    if (title) {
      heading = title[1];
    } else {
      rows.push({heading, text:line.replace(/^[-*•]\s+/, "")});
    }
  }
  if (!rows.length && heading) rows.push({heading:"",text:heading});
  return rows;
});
const item = computed(() => items.value[position.value]);
let listRequest, detailRequest, refreshTimer;
function caption(entry) {
  if (!entry.createdAt) return entry.title;
  const date = new Date(entry.createdAt * 1000);
  const pad = value => String(value).padStart(2, "0");
  return date.getFullYear() + "年" + pad(date.getMonth()+1) + "月" + pad(date.getDate()) + "日 " +
    pad(date.getHours()) + "时" + pad(date.getMinutes()) + "分" + pad(date.getSeconds()) + "秒  " + entry.title;
}
function toggle(event) {
  clearInterval(refreshTimer);
  if (event.target.open) {
    if (!busy.value && !loaded.value) load();
    refreshTimer = setInterval(() => {
      if (!selected.value && !busy.value && entries.value.length <= 20) load();
    }, 5000);
  }
}
async function load(more = false) {
  listRequest?.abort();
  const request = listRequest = new AbortController();
  busy.value = true;
  try {
    const cursor = more ? "?id=" + entries.value.at(-1).id : "";
    const result = await readRecord(props.api,"/api/analysis/history" + cursor,request.signal);
    if (request.signal.aborted) return;
    entries.value = more ? [...entries.value,...result.entries] : result.entries;
    hasMore.value = result.hasMore;
    loaded.value = true;
    listError.value = "";
  } catch (e) {
    if (!request.signal.aborted) listError.value = e.message;
  } finally {
    if (request === listRequest) busy.value = false;
  }
}
async function show(entry) {
  detailRequest?.abort();
  const request = detailRequest = new AbortController();
  selected.value = entry;
  answer.value = detailError.value = "";
  position.value = 0;
  reading.value = true;
  try {
    const result = await readRecord(props.api,"/api/analysis/detail?id=" + entry.id,request.signal);
    if (!request.signal.aborted) answer.value = result.summary || "";
  } catch (e) {
    if (!request.signal.aborted) detailError.value = e.message;
  } finally {
    if (request === detailRequest) reading.value = false;
  }
}
function back() {
  detailRequest?.abort();
  selected.value = null;
}
onMounted(() => load());
watch(() => props.revision, () => load());
onBeforeUnmount(() => { clearInterval(refreshTimer); listRequest?.abort(); detailRequest?.abort(); });
</script>
<template>
  <details class="analysis-history" @toggle="toggle"><summary>历史分析记录</summary>
    <div v-if="selected">
      <button type="button" class="quiet" @click="back">返回记录列表</button>
      <h3>{{ caption(selected) }}</h3>
      <small>{{ [selected.provider,scopes[selected.scope],selected.throughDay && '截至 ' + selected.throughDay].filter(Boolean).join(' · ') }}</small>
      <p v-if="selected.contextDay">关联日期 {{ selected.contextDay }}</p>
      <p v-if="detailError" role="alert">{{ detailError }} <button type="button" @click="show(selected)">重试</button></p>
      <p v-else-if="reading" role="status">正在读取分析…</p>
      <div v-else-if="item">
        <h4 v-if="item.heading">{{ item.heading }}</h4>
        <p class="analysis-answer" aria-live="polite"><template v-for="(part,i) in item.text.split(/(\*\*.+?\*\*)/g)" :key="i"><strong v-if="part.startsWith('**') && part.endsWith('**')">{{ part.slice(2,-2) }}</strong><template v-else>{{ part }}</template></template></p>
        <nav v-if="items.length > 1" aria-label="分析条目">
          <button type="button" class="quiet" :disabled="position === 0" @click="position--">上一条</button>
          第 {{ position + 1 }} / {{ items.length }} 条
          <button type="button" class="quiet" :disabled="position + 1 >= items.length" @click="position++">下一条</button>
        </nav>
      </div>
      <p v-else>这条记录没有分析正文。</p>
    </div>
    <template v-else>
      <ul v-if="entries.length"><li v-for="entry in entries" :key="entry.id">
        <button type="button" class="quiet" @click="show(entry)">{{ caption(entry) }}
          <small>{{ [entry.provider, scopes[entry.scope]].filter(Boolean).join(' · ') }}</small>
        </button></li></ul>
      <p v-if="listError" role="alert">{{ listError }} <button type="button" @click="load()">重新读取</button></p>
      <p v-else-if="busy && !loaded">正在读取记录…</p><p v-else-if="!entries.length">暂无分析记录。</p>
      <button v-if="hasMore" type="button" class="quiet" :disabled="busy" @click="load(true)">更早的记录</button>
    </template>
  </details>
</template>
<style scoped>
.analysis-history { background:white; border:1px solid #d4dfda; margin-bottom:1rem; padding:.75rem 1rem; }
.analysis-history summary { color:#265c4e; cursor:pointer; }
.analysis-history ul { padding:0; list-style:none; }
.analysis-history li { border-bottom:1px solid #e1e9e5; }
.analysis-history li button { text-align:left; width:100%; padding:.75rem 0; }
.analysis-history small { display:block; color:#526960; }
.analysis-answer { white-space:pre-wrap; overflow-wrap:anywhere; line-height:1.65; }
@media print { .analysis-history { display:none; } }
</style>
