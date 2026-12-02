<script setup>
import {nextTick, onMounted, onBeforeUnmount, ref, watch} from "vue";
import {readRecord} from "./read-record.js";
const props = defineProps({api: Function, revision: Number, active: Boolean, detail: Boolean});
const emit = defineEmits(["count", "back", "open-detail", "back-detail"]);
const entries = ref([]), busy = ref(false), listError = ref("");
const selected = ref(null), body = ref(null), bodyError = ref(""), bodyBusy = ref(false);
const deleting = ref(false), deleteError = ref("");
let scope, detailScope, listScroll = 0, timer;
const scopes = {metric:"当前指标历史",source:"所选导入文件",report:"所选日期整份报告",comparison:"报告对比"};
const dateFormat = new Intl.DateTimeFormat("zh-CN", {dateStyle:"long", timeStyle:"medium", hour12:false});
function paragraphs(answer) {
  return answer.split(/\r?\n/).map(line => line.trim()).filter(Boolean).map(line => {
    const heading = line.match(/^#{1,6}\s+(.+)$/) || line.match(/^\*\*(.+?)\*\*[:：]?$/);
    const text = heading ? heading[1] : line.replace(/^[-*•]\s+/, "");
    return {tag:heading ? "h3" : "p", parts:text.split(/(\*\*.+?\*\*)/g)};
  });
}
function date(entry) {
  if (!entry.createdAt) return "";
  return dateFormat.format(new Date(entry.createdAt * 1000));
}
async function load(background = false) {
  if (busy.value || deleting.value) return;
  const signal = scope.signal;
  busy.value = true;
  try {
    const seen = new Set(), rows = [];
    let cursor = "";
    do {
      const result = await readRecord(props.api, "/api/analysis/history" + cursor, signal);
      if (signal.aborted) return;
      const page = result.entries || [];
      if (!cursor) {
        const total = Number.isSafeInteger(result.total) ? result.total : (result.hasMore ? null : page.length);
        emit("count", total);
        if (!props.active || props.detail) return;
        if (background && !listError.value && total === entries.value.length && page[0]?.id === entries.value[0]?.id) return;
      }
      for (const entry of page) {
        if (!entry.id || seen.has(entry.id)) throw Error("历史记录列表有重复或缺少编号，请重试。");
        seen.add(entry.id);
        rows.push(entry);
      }
      if (!result.hasMore) break;
      if (!page.length) throw Error("历史记录未读完，请重试。");
      cursor = "?id=" + encodeURIComponent(page.at(-1).id);
    } while (true);
    entries.value = rows;
    listError.value = "";
  } catch (error) {
    if (!signal.aborted) { listError.value = error.message; emit("count", null); }
  } finally { if (!signal.aborted) busy.value = false; }
}
async function loadBody() {
  detailScope?.abort();
  const request = detailScope = new AbortController();
  body.value = null;
  bodyError.value = "";
  bodyBusy.value = true;
  try {
    const result = await readRecord(props.api, "/api/analysis/detail?id=" + encodeURIComponent(selected.value.id), request.signal);
    if (!request.signal.aborted) body.value = paragraphs(result.summary || "");
  } catch (error) {
    if (!request.signal.aborted) bodyError.value = error.message;
  } finally { if (!request.signal.aborted) bodyBusy.value = false; }
}
async function remove(entry) {
  if (deleting.value || busy.value || (props.detail && bodyBusy.value)) return;
  deleteError.value = "";
  const requestScope = scope;
  deleting.value = true;
  try {
    if (!window.confirm(`确定删除「${entry.title}」？\n${date(entry) || "日期未知"}`)) return;
    const result = await props.api("/api/analysis/history?id=" + encodeURIComponent(entry.id), {method:"DELETE", signal:requestScope.signal});
    if (requestScope.signal.aborted || scope !== requestScope || !props.active) return;
    if (result.deleted !== true) throw Error("删除未确认，请重试。");
    entries.value = entries.value.filter(item => item.id !== entry.id);
    emit("count", entries.value.length);
    if (selected.value?.id === entry.id) emit("back-detail");
  } catch (error) {
    if (!requestScope.signal.aborted && scope === requestScope && props.active) deleteError.value = error.message || "删除失败，请重试。";
  } finally { if (scope === requestScope) deleting.value = false; }
}
function open(entry) {
  if (deleting.value) return;
  deleteError.value = "";
  listScroll = window.scrollY;
  selected.value = entry;
  emit("open-detail");
  void loadBody();
  nextTick(() => window.scrollTo(0, 0));
}
watch(() => props.detail, (detail, previous) => {
  if (!detail && previous) {
    detailScope?.abort();
    bodyBusy.value = false;
    bodyError.value = "";
    deleteError.value = "";
    const id = selected.value?.id;
    selected.value = null;
    nextTick(() => {
      document.getElementById("analysis-record-" + id)?.focus({preventScroll:true});
      window.scrollTo(0, listScroll);
    });
  }
});
watch([() => props.active, () => props.revision], ([active], previous) => {
  if (active && previous?.[0] && props.detail) return;
  scope?.abort();
  detailScope?.abort();
  scope = new AbortController();
  entries.value = [];
  selected.value = null;
  bodyBusy.value = false;
  bodyError.value = "";
  deleting.value = false;
  deleteError.value = "";
  busy.value = false;
  listError.value = "";
  void load();
}, {immediate:true});
onMounted(() => { timer = setInterval(() => { if (!document.hidden) void load(true); }, 15000); });
onBeforeUnmount(() => { clearInterval(timer); scope?.abort(); detailScope?.abort(); });
</script>
<template>
  <section class="analysis-history">
    <template v-if="detail && selected">
      <button type="button" class="quiet back" :disabled="deleting" @click="emit('back-detail')">← 返回历史记录</button>
      <button type="button" class="quiet" :disabled="deleting || bodyBusy" @click="remove(selected)">删除这条记录</button>
      <p v-if="deleteError" role="alert">{{ deleteError }}</p>
      <h1>{{ selected.title }}</h1>
      <p>编号 {{ entries.findIndex(entry => entry.id === selected.id) + 1 }} · {{ date(selected) }}</p>
      <p>{{ [selected.provider === "GPT" ? "ChatGPT" : selected.provider, scopes[selected.scope] || selected.scope, selected.throughDay && "截至 " + selected.throughDay].filter(Boolean).join(" · ") }}</p>
      <p v-if="selected.contextDay">关联日期 {{ selected.contextDay }}</p>
      <p v-if="bodyError" role="alert">{{ bodyError }} <button type="button" @click="loadBody">重试</button></p>
      <p v-else-if="bodyBusy" role="status">正在读取分析…</p>
      <div v-else-if="body?.length" class="analysis-answer">
        <component :is="paragraph.tag" v-for="(paragraph,index) in body" :key="index">
          <template v-for="(part,i) in paragraph.parts" :key="i"><strong v-if="i % 2">{{ part.slice(2,-2) }}</strong><template v-else>{{ part }}</template></template>
        </component>
      </div>
      <p v-else>这条记录没有分析正文。</p>
    </template>
    <template v-else>
      <button type="button" class="quiet back" :disabled="deleting" @click="emit('back')">← 返回档案</button>
      <h1>历史分析记录</h1>
      <p v-if="deleteError" role="alert">{{ deleteError }}</p>
      <p v-if="listError" role="alert">{{ listError }} <button type="button" @click="load()">重新读取</button></p>
      <p v-else-if="busy && !entries.length" role="status">正在读取记录…</p>
      <p v-else-if="!entries.length">暂无分析记录。</p>
      <ol class="history-list">
        <li v-for="(entry, index) in entries" :key="entry.id">
          <button :id="'analysis-record-' + entry.id" type="button" class="history-link"
            :disabled="deleting || busy" :aria-label="'编号 ' + (index + 1) + '，' + date(entry) + '，' + entry.title" @click="open(entry)">
            <span class="history-number">{{ index + 1 }}.</span>
            <span class="history-date">{{ date(entry) }}</span>
            <strong>{{ entry.title }}</strong>
          </button>
          <button type="button" class="quiet history-delete" :disabled="deleting || busy" :aria-label="'删除 ' + entry.title + ' ' + date(entry)" @click="remove(entry)">删除</button>
        </li>
      </ol>
    </template>
  </section>
</template>
<style scoped>
.analysis-history { background:white; border:1px solid #d4dfda; padding:1rem; }
.history-list { list-style:none; margin:0; padding:0; }
.history-list li { display:flex; align-items:center; border-top:1px solid #d4dfda; }
.history-delete { flex-shrink:0; }
.history-link { flex:1; min-width:0; display:grid; grid-template-columns:3ch minmax(11.5rem, max-content) 1fr; align-items:baseline; gap:.25rem .75rem; text-align:left; padding:.85rem .5rem; background:none; border:0; color:inherit; cursor:pointer; }
.history-link:hover, .history-link:focus-visible { background:#eef5f1; }
.history-number, .history-date { font-variant-numeric:tabular-nums; color:#526961; }
.history-link strong { overflow-wrap:anywhere; }
@media (max-width:600px) {
  .history-link { grid-template-columns:3ch minmax(0, 1fr); }
  .history-link strong { grid-column:2; }
}
.analysis-answer { white-space:pre-wrap; overflow-wrap:anywhere; line-height:1.65; }
@media print { .analysis-history { display:none; } }
</style>
