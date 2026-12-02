<script setup>
import { nextTick, onBeforeUnmount, onMounted, ref } from 'vue'
import { request } from '../../services/session.js'

defineOptions({ options: { styleIsolation: 'apply-shared' } })
const emit = defineEmits(['back', 'count'])
const entries = ref([])
const selected = ref(null)
const paragraphs = ref([])
const busy = ref(true)
const error = ref('')
const deleting = ref(false), deleteError = ref('')
const scopes = { metric: '当前指标历史', source: '所选导入文件', report: '所选日期整份报告', comparison: '报告对比' }
let generation = 0
let listScroll = 0

function timestamp(seconds) {
  if (!seconds) return ''
  const date = new Date(Number(seconds) * 1000)
  const pad = value => String(value).padStart(2, '0')
  return date.getFullYear() + '年' + (date.getMonth() + 1) + '月' + date.getDate() + '日 ' +
    [date.getHours(), date.getMinutes(), date.getSeconds()].map(pad).join(':')
}
function formatParagraphs(text) {
  return String(text || '').split(/\r?\n/).map(line => line.trim()).filter(Boolean).map(line => {
    const heading = line.match(/^#{1,6}\s+(.+)$/) || line.match(/^\*\*(.+?)\*\*[:：]?$/)
    const content = heading ? heading[1] : line.replace(/^[-*•]\s+/, '• ')
    return { heading: Boolean(heading), parts: content.split(/(\*\*.+?\*\*)/g).map((part, index) => ({
      bold: Boolean(index % 2), text: index % 2 ? part.slice(2, -2) : part,
    })) }
  })
}
async function loadList() {
  const ticket = ++generation
  busy.value = true
  error.value = ''
  const rows = []
  const seen = new Set()
  let cursor = ''
  try {
    while (true) {
      const result = await request('/api/analysis/history' + cursor)
      if (ticket !== generation) return
      const page = result.entries || []
      for (const entry of page) {
        if (!entry.id || seen.has(entry.id)) throw Error('历史记录列表有重复或缺少编号，请重新读取。')
        seen.add(entry.id)
        rows.push({ ...entry, index: rows.length + 1, date: timestamp(entry.createdAt) })
      }
      if (!result.hasMore) break
      if (!page.length) throw Error('历史记录未读完，请重新读取。')
      cursor = '?id=' + encodeURIComponent(page[page.length - 1].id)
    }
    entries.value = rows
    emit('count', rows.length)
  } catch (cause) {
    if (ticket === generation) error.value = cause.message
  } finally {
    if (ticket === generation) busy.value = false
  }
}
async function remove(entry) {
  if (deleting.value || busy.value) return
  deleteError.value = ''
  deleting.value = true
  try {
    const confirmed = await new Promise((resolve, reject) => uni.showModal({
      title: '删除历史分析',
      content: `确定删除「${entry.title}」？\n${entry.date || '日期未知'}`,
      confirmText: '删除',
      success: result => resolve(result.confirm),
      fail: reject,
    }))
    if (!confirmed) return
    const result = await request('/api/analysis/history?id=' + encodeURIComponent(entry.id), undefined, 'DELETE')
    if (result.deleted !== true) throw Error('删除未确认，请重试。')
    entries.value = entries.value.filter(item => item.id !== entry.id).map((item, index) => ({ ...item, index: index + 1 }))
    emit('count', entries.value.length)
    if (selected.value?.id === entry.id) backToList()
  } catch (cause) { deleteError.value = cause.message || '删除失败，请重试。' }
  finally { deleting.value = false }
}
async function open(entry) {
  if (deleting.value) return
  const ticket = ++generation
  if (!selected.value) {
    listScroll = await new Promise(resolve => uni.createSelectorQuery().selectViewport()
      .scrollOffset(offset => resolve(offset?.scrollTop || 0)).exec())
    if (ticket !== generation) return
  }
  selected.value = entry
  paragraphs.value = []
  busy.value = true
  error.value = ''
  nextTick(() => { if (ticket === generation) uni.pageScrollTo({ scrollTop: 0, duration: 0 }) })
  try {
    const result = await request('/api/analysis/detail?id=' + encodeURIComponent(entry.id))
    if (ticket === generation) paragraphs.value = formatParagraphs(result.summary)
  } catch (cause) {
    if (ticket === generation) error.value = cause.message
  } finally {
    if (ticket === generation) busy.value = false
  }
}
function backToList() {
  ++generation
  selected.value = null
  paragraphs.value = []
  busy.value = false
  error.value = ''
  nextTick(() => uni.pageScrollTo({ scrollTop: listScroll, duration: 0 }))
}
onMounted(loadList)
onBeforeUnmount(() => { ++generation })
</script>

<template>
  <view class="history">
    <template v-if="selected">
      <button class="client-quiet back" :disabled="deleting" @click="backToList">← 返回历史记录</button>
      <button class="client-quiet" :disabled="deleting || busy" @click="remove(selected)">删除这条记录</button>
      <view v-if="deleteError" class="error">{{ deleteError }}</view>
      <view class="title">{{ selected.title }}</view>
      <view class="meta">编号 {{ selected.index }} · {{ selected.date }}</view>
      <view class="meta">{{ selected.provider === 'GPT' ? 'ChatGPT' : selected.provider }} · {{ scopes[selected.scope] || selected.scope }}<text v-if="selected.throughDay"> · 截至 {{ selected.throughDay }}</text></view>
      <view v-if="selected.contextDay" class="meta">关联日期 {{ selected.contextDay }}</view>
      <view v-if="error" class="error">{{ error }} <button class="client-quiet" @click="open(selected)">重试</button></view>
      <view v-else-if="busy" class="meta">正在读取分析…</view>
      <template v-else-if="paragraphs.length">
        <view v-for="(paragraph, index) in paragraphs" :key="index" class="paragraph" :class="{ heading: paragraph.heading }">
          <text v-for="(part, partIndex) in paragraph.parts" :key="partIndex" selectable :class="{ bold: part.bold }">{{ part.text }}</text>
        </view>
      </template>
      <view v-else>这条记录没有分析正文。</view>
    </template>
    <template v-else>
      <button class="client-quiet back" :disabled="deleting" @click="emit('back')">← 返回档案</button>
      <view class="title">历史分析记录</view>
      <view v-if="deleteError" class="error">{{ deleteError }}</view>
      <view v-if="error" class="error">{{ error }} <button class="client-quiet" @click="loadList">重新读取</button></view>
      <view v-else-if="busy" class="meta">正在读取记录…</view>
      <view v-else-if="!entries.length" class="meta">暂无分析记录。</view>
      <view v-for="entry in entries" :key="entry.id" class="history-row">
        <button class="history-item" :disabled="deleting || busy" @click="open(entry)">
          <text class="number">{{ entry.index }}.</text>
          <view class="entry"><text class="meta">{{ entry.date }}</text><text class="bold">{{ entry.title }}</text></view>
        </button>
        <button class="client-quiet delete-button" :disabled="deleting || busy" :aria-label="'删除 ' + entry.title + ' ' + entry.date" @click="remove(entry)">删除</button>
      </view>
    </template>
  </view>
</template>

<style scoped>
.history { padding: clamp(16px, 4vw, 32px); border: 1px solid #d4dfda; background: #fff; }
.back { padding-left: 0; }
.title { margin: 10px 0 20px; font-weight: 700; font-size: 24px; overflow-wrap: anywhere; }
.meta, .number { color: #597168; font-size: 14px; }
.meta { margin: 5px 0; }
.history-row { display: flex; align-items: center; border-top: 1px solid #d4dfda; }
.delete-button { flex-shrink: 0; }
.history-item { flex: 1; min-width: 0; display: flex; gap: 12px; align-items: baseline; width: 0; padding: 12px 4px; border-top: 0; margin: 0; border-radius: 0; background: #fff; text-align: left; line-height: 1.5; font-size: 16px; color: #172925; }
.history-item::after { border: none; }
.number { min-width: 22px; }
.entry { display: flex; flex-direction: column; min-width: 0; overflow-wrap: anywhere; }
.bold, .heading { font-weight: 700; }
.paragraph { margin-top: 12px; line-height: 1.65; overflow-wrap: anywhere; white-space: pre-wrap; }
.heading { font-size: 18px; }
.error { color: #9b4516; }
</style>
