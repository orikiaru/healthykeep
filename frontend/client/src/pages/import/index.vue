<script setup>
import { computed, markRaw, ref, watch } from 'vue'
import { onHide, onLoad, onShow, onUnload } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import AiProgress from '../../components/AiProgress.vue'
import ReportEditor from '../archive/ReportEditor.vue'
import { request, restoreSession } from '../../services/session.js'
import { backToArchive } from '../../services/navigation.js'
import { chooseReportFiles, maxReportFiles, prepareReportFile, uploadOriginal, recognizeFile, previewReportFile, readReportText, supportsTextReview } from '../../services/report-files.js'
import { queueRow, recognizeRow, runAvailable } from './import-queue.js'
import { documentRoutes, providersForFiles } from '../../services/report-files-types.js'

const mode = ref('import')
const rows = ref([])
const fileRoutes = ref(documentRoutes({}))
const routes = computed(() => providersForFiles(fileRoutes.value, rows.value.map(row => row.file.type)))
const routeKeys = ref({})
const provider = ref('')
const providerIndex = computed(() => Math.max(0, routes.value.indexOf(provider.value)))
const routeNames = computed(() => routes.value.map(name => {
  const label = name === 'GPT' ? 'ChatGPT' : name
  return routeKeys.value[name] ? label + ' · ' + routeKeys.value[name] : label
}))
const concurrency = ref(1)
const agreed = ref(false)
watch(routes, available => {
  if (!available.includes(provider.value)) {
    provider.value = available[0] || ''
    agreed.value = false
  }
})
const choosing = ref(false)
const started = ref(false)
const loading = ref(false)
const status = ref('')
const routeError = ref('')
const pending = ref([])
const pendingError = ref('')
const listLoaded = ref(false)
const opening = ref(0)
const review = ref(null)
const removing = ref(false)
const ready = computed(() => rows.value.some(row => row.state === 'ready'))
const activeRows = computed(() => rows.value.some(row => row.active || row.state === 'queued'))
const remainingSlots = computed(() => maxReportFiles - rows.value.length)
const states = {
  skipped: '已跳过重复 PDF',
  ready: '待开始', queued: '排队中', checking: '正在检查已有表单…', preparing: '正在准备文件…', uploading: '正在保存原件…',
  waiting: '等待可用识别名额…', recognizing: '正在识别并核对结果…', done: '识别完成，待核对', resolved: '已处理', failed: '识别失败', cancelled: '已取消排队',
}
let nextKey = 0
let live = true
let listVersion = 0
let poll
let visible = true

async function loadRoutes() {
  loading.value = true
  routeError.value = ''
  try {
    const data = await request('/api/archive')
    if (!live) return
    fileRoutes.value = documentRoutes(data)
    concurrency.value = Number.isSafeInteger(data.importConcurrency) && data.importConcurrency > 0 ? data.importConcurrency : 1
    await Promise.all(providersForFiles(fileRoutes.value, []).map(async name => {
      try {
        const key = await request('/api/account/model-key?provider=' + encodeURIComponent(name))
        if (live) routeKeys.value[name] = key.configured ? '个人密钥' : '平台额度'
      } catch { /* Provider availability comes from the archive response. */ }
    }))
  } catch (error) {
    if (live) routeError.value = error.message
  } finally { if (live) loading.value = false }
}
async function refreshPending() {
  const version = ++listVersion
  try {
    const result = await request('/api/import/pending')
    if (live && version === listVersion) {
      pending.value = result.sources || []
      pendingError.value = ''
      listLoaded.value = true
    }
  } catch (error) {
    if (live && version === listVersion) pendingError.value = error.message
  }
}
function startPolling() {
  clearInterval(poll)
  if (visible && !review.value && mode.value === 'pending') poll = setInterval(refreshPending, 15000)
}
function showPending() {
  mode.value = 'pending'
  status.value = ''
  void refreshPending()
  startPolling()
}
function showImport() {
  mode.value = 'import'
  status.value = ''
  startPolling()
}
onLoad(async options => {
  if (options?.mode === 'pending') mode.value = 'pending'
  if (!await restoreSession()) { if (live) uni.redirectTo({url:'/pages/login/index'}); return }
  if (!live) return
  void loadRoutes()
  void refreshPending()
  startPolling()
})
onShow(() => { visible = true; startPolling() })
onHide(() => { visible = false; clearInterval(poll) })
onUnload(() => { live = false; clearInterval(poll) })

async function choose(kind = 'mixed') {
  if (choosing.value || started.value || !remainingSlots.value) return
  choosing.value = true
  status.value = ''
  try {
    const files = await chooseReportFiles(kind, remainingSlots.value)
    if (!live || !files.length) return
    rows.value.push(...files.map(file => queueRow(markRaw(file), ++nextKey)))
    agreed.value = false
  } catch (error) { if (live) status.value = error.message }
  finally { if (live) choosing.value = false }
}
function resetSelection() {
  rows.value = []
  agreed.value = started.value = false
  status.value = ''
}
function removeRow(row) {
  if (started.value || choosing.value) return
  rows.value = rows.value.filter(item => item.key !== row.key)
  agreed.value = false
}
function start() {
  if (choosing.value || started.value || !agreed.value || !routes.value.includes(provider.value) || !ready.value) return
  started.value = true
  rows.value.forEach(row => { if (row.state === 'ready') row.state = 'queued' })
  pump()
}
function pump() {
  if (live && agreed.value) runAvailable(rows.value, concurrency.value, run)
}
async function run(row) {
  try {
    await recognizeRow(row, {
      provider: provider.value, alive: () => live && row.state !== 'resolved',
      prepare: prepareReportFile, upload: uploadOriginal, recognize: recognizeFile,
      pending: id => request('/api/import/pending?id=' + encodeURIComponent(id)),
      wait: ms => new Promise(resolve => setTimeout(resolve, ms)),
    })
    if (live && row.state === 'done') void refreshPending()
  } catch (error) {
    if (live) { row.error = error.message; row.state = 'failed' }
  } finally {
    row.active = false
    pump()
  }
}
function retry(row) {
  if (row.active || !agreed.value || !provider.value) return
  row.state = 'queued'
  pump()
}
async function readText(row) {
  row.readingText = true
  try {
    const text = await readReportText(row.file)
    if (live) row.reviewText = text || '没有提取到可核对的文字。'
  } catch (error) { if (live) row.reviewText = error.message }
  finally { row.readingText = false }
}
async function preview(item) {
  try { await previewReportFile(item) }
  catch (error) { if (live) status.value = error.message }
}
const reviewingSource = computed(() => review.value?.source || null)
function showReview(source, draft, file = null) {
  review.value = { source: { ...source, mimeType: source.mimeType || 'application/pdf' }, draft, file }
  status.value = ''
  startPolling()
}
async function openPending(source) {
  if (opening.value) return
  opening.value = source.id
  status.value = ''
  try {
    const draft = await request('/api/import/pending?id=' + encodeURIComponent(source.id))
    if (live && mode.value === 'pending') showReview(source, draft)
  } catch (error) { if (live) status.value = error.message }
  finally { if (live) opening.value = 0 }
}
function closeReview(message = '') {
  review.value = null
  status.value = message
  void refreshPending()
  startPolling()
}
function resolveReview(message) {
  const sourceId = review.value.source.id
  const row = rows.value.find(item => item.source?.id === sourceId)
  if (row) { row.state = 'resolved'; row.draft = null }
  pending.value = pending.value.filter(item => item.id !== sourceId)
  closeReview(message)
}
async function discard() {
  if (removing.value || !review.value) return
  removing.value = true
  const source = review.value.source
  try {
    const confirmed = await new Promise(resolve => uni.showModal({ title: '删除待确认表单', content: '确定删除「' + source.name + '」的整份待确认表单？', confirmText: '删除', success: result => resolve(result.confirm), fail: () => resolve(false) }))
    if (!confirmed || !live) return
    await request('/api/import/pending', {sourceIds:[source.id]}, 'DELETE')
    if (live) resolveReview('已删除待确认表单。')
  } catch (error) { if (live) status.value = error.message }
  finally { if (live) removing.value = false }
}
function size(bytes) { return (bytes / 1024).toFixed(1) + ' KB' }
</script>

<template>
  <view>
    <BrandHeader />
    <view class="client-main">
      <ReportEditor v-if="review" :key="review.source.id" :draft="review.draft" :source="reviewingSource" :removing="removing"
        @back="closeReview()" @saved="resolveReview('报告已保存。')" @discard="discard" @preview="preview(review.file || review.source)" />
      <view v-else class="panel">
        <button class="client-quiet back" @click="backToArchive">← 返回档案</button>
        <view class="title">{{ mode === 'pending' ? '待确认表单' : '照片 / PDF 识别录入' }}</view>
        <template v-if="mode === 'pending'">
          <view class="actions">
            <button class="client-quiet" @click="showImport">选择文件</button>
            <button class="client-quiet" @click="refreshPending">刷新表单</button>
          </view>
          <view v-if="pendingError" class="error">{{ pendingError }}</view>
          <view v-else-if="!listLoaded" class="note">正在读取…</view>
          <view v-else-if="!pending.length" class="note">暂无待确认表单。</view>
          <view v-for="source in pending" :key="source.id" class="file-card">
            <text class="filename">{{ source.name }}</text>
            <button class="client-quiet" :disabled="!!opening" @click="openPending(source)">核对表单</button>
          </view>
        </template>
        <template v-else>
          <view class="actions">
            <!-- #ifdef MP-WEIXIN -->
            <button class="client-primary" :disabled="choosing || started || !remainingSlots" @click="choose('pdf')">从聊天选择 PDF</button>
            <button class="client-quiet" :disabled="choosing || started || !remainingSlots" @click="choose()">照片或聊天文件</button>
            <!-- #endif -->
            <!-- #ifndef MP-WEIXIN -->
            <button class="client-primary" :disabled="choosing || started || !remainingSlots" @click="choose()">选择照片或 PDF</button>
            <!-- #endif -->
            <button class="client-quiet" @click="showPending">待确认表单{{ listLoaded ? '（' + pending.length + '）' : '' }}</button>
          </view>
          <view class="note">已选 {{ rows.length }} / {{ maxReportFiles }} 份。可多选或分次追加照片和 PDF，每份最多 8 MB，逐份识别、核对。</view>
          <view v-if="loading && !routes.length" class="note">正在读取模型线路…</view>
          <view v-else-if="routeError" class="error">{{ routeError }} <button class="client-quiet" @click="loadRoutes">重试</button></view>
          <view v-else-if="!routes.length" class="note">当前没有可识别原件的模型线路。</view>
          <template v-else-if="rows.length">
            <view class="option">识别模型
              <picker :range="routeNames" :value="providerIndex" :disabled="started" @change="provider=routes[Number($event.detail.value)]; agreed=false">
                <view class="picker">{{ routeNames[providerIndex] }}　⌄</view>
              </picker>
            </view>
            <view class="note">最多同时识别 {{ concurrency }} 份。每份独立解析两次，有分歧时再核对一次。离开后可从待确认表单继续核对，尚未提交的文件需要重新选择。</view>
            <checkbox-group class="option" @change="agreed = !!$event.detail.value.length">
              <label><checkbox value="consent" :checked="agreed" :disabled="started" />文件可能包含姓名等个人信息。同意将所选原件的识别副本发送给 {{ routeNames[providerIndex] }}</label>
            </checkbox-group>
            <button class="client-primary" :disabled="!ready || !agreed || choosing" @click="start">{{ rows.length > 1 ? '开始批量识别' : '开始识别' }}</button>
          </template>
          <view v-for="row in rows" :key="row.key" class="file-card">
            <view class="filename">{{ row.file.name }}</view>
            <view class="note">原件 {{ size(row.file.size) }}{{ row.sendSize ? ' · 发送 ' + size(row.sendSize) : '' }}</view>
            <checkbox-group v-if="row.file.type.startsWith('image/')" class="option" @change="row.imaging = !!$event.detail.value.length; agreed = false">
              <label><checkbox value="original" :checked="row.imaging" :disabled="started" />CT / 核磁影像，保留原图</label>
            </checkbox-group>
            <view class="actions">
              <button class="client-quiet" @click="preview(row.file)">查看原件</button>
              <button v-if="supportsTextReview && !started" class="client-quiet" :disabled="row.readingText" @click="readText(row)">{{ row.readingText ? '正在读取…' : '读取本机文字以核对' }}</button>
              <button v-if="!started" class="client-quiet" :disabled="choosing" @click="removeRow(row)">移除</button>
            </view>
            <textarea v-if="row.reviewText" class="review-text" disabled :maxlength="-1" :value="row.reviewText" />
            <text>{{ states[row.state] }}</text>
            <AiProgress v-if="row.state === 'recognizing'" :state="row.progress" />
            <text v-if="row.state === 'done' && row.draft.day"> · 体检日期 {{ row.draft.day }}</text>
            <view v-if="row.error" class="error">{{ row.error }}</view>
            <button v-if="row.state === 'queued'" class="client-quiet" @click="row.state = 'cancelled'">取消排队</button>
            <button v-if="row.state === 'failed'" class="client-quiet" @click="retry(row)">重试此文件</button>
            <button v-if="row.state === 'done'" class="client-primary" @click="showReview(row.source,row.draft,row.file)">核对表单</button>
          </view>
          <button v-if="started && !activeRows" class="client-quiet" @click="resetSelection">重新选文件</button>
        </template>
      </view>
      <view v-if="status" class="status">{{ status }}</view>
    </view>
  </view>
</template>

<style scoped>
.panel { background: #fff; border: 1px solid #d4dfda; padding: 20px; }
.title { margin: 12px 0 20px; font-weight: 700; font-size: 26px; }
.actions, .option { display: flex; flex-wrap: wrap; align-items: center; gap: 10px; margin: 12px 0; }
.back { padding-left: 0; }
.note { color: #597168; font-size: 14px; margin: 10px 0; }
.picker { padding: 8px 12px; border: 1px solid #acbcb6; border-radius: 4px; }
.file-card { padding: 14px 0; margin: 8px 0; border-top: 1px solid #d4dfda; }
.file-card button { margin-top: 4px; }
.filename { font-weight: 650; overflow-wrap: anywhere; }
.review-text { box-sizing: border-box; width: 100%; height: 150px; margin: 8px 0; border: 1px solid #d4dfda; }
.error, .status { color: #88401c; margin: 12px 0; }
</style>
