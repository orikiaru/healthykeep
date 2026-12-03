<script setup>
import { computed, reactive, ref, watch } from 'vue'
import { onHide, onLoad, onShow, onUnload } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import AiProgress from '../../components/AiProgress.vue'
import { request, forgetPassword, clearSession, restoreSession } from '../../services/session.js'
import MetricReport from './MetricReport.vue'
import ReportEditor from './ReportEditor.vue'
import { previewReportFile } from '../../services/report-files.js'
import { createAnalysisHistory } from '../../services/analysis-history.js'

const metricReport = ref(null)
onHide(() => metricReport.value?.resetPrivate())
const archive = ref(null)
const selectedIndex = ref(0)
const sourcesById = computed(() => Object.fromEntries((archive.value?.reports || []).flatMap(report => (report.sources || []).map(source => [source.id, source]))))
const selectedReport = computed(() => archive.value?.reports[selectedIndex.value] || null)
const detail = ref(null)
const detailError = ref('')
const status = ref('')
const loading = ref(false)
const busy = ref(false)
const mode = ref('archive')
const editingReport = ref(null)
const accountOpen = ref(false)
const currentPassword = ref('')
const newPassword = ref('')
const providerIndex = ref(0)
const provider = computed(() => archive.value?.providers?.[providerIndex.value] || '')
const summaryState = reactive({})
const summaryActions = createAnalysisHistory(summaryState, {
  path: '/api/summary', request,
  onGenerated: () => refreshCounts(viewGeneration),
})
const historyCount = ref(null), pendingCount = ref(null)
let refreshOnReturn = false
let refreshCountsOnReturn = false
let viewGeneration = 0
let detailGeneration = 0
let countsGeneration = 0

watch([provider, () => archive.value?.reports, mode], ([name, reports, page]) => {
  summaryActions.select(page === 'archive' && name && reports?.length >= 2 ? {provider:name} : null)
})

async function loadDetail() {
  const generation = ++detailGeneration
  detail.value = null
  detailError.value = ''
  if (!selectedReport.value) return
  try {
    const result = await request('/api/report?id=' + encodeURIComponent(selectedReport.value.id))
    if (!Array.isArray(result?.rows)) throw Error('未能读取报告指标，请重试。')
    if (generation === detailGeneration) detail.value = result
  } catch (error) {
    if (generation === detailGeneration) detailError.value = error.message
  }
}

async function reload(wantedDay) {
  const generation = ++viewGeneration
  loading.value = true
  status.value = ''
  try {
    const result = await request('/api/archive')
    if (generation !== viewGeneration) return
    archive.value = result
    selectedIndex.value = Math.max(0, result.reports.findIndex(report => report.day === wantedDay))
    providerIndex.value = 0
    refreshCounts(generation)
    await loadDetail()
  } catch (error) {
    if (generation === viewGeneration) status.value = error.message
  } finally {
    if (generation === viewGeneration) loading.value = false
  }
}

function refreshCounts(generation) {
  const ticket = ++countsGeneration
  for (const [path, counter, count] of [
    ['/api/analysis/history', historyCount, value => value.total ?? value.entries?.length],
    ['/api/import/pending', pendingCount, value => value.sources?.length],
  ]) {
    request(path).then(value => {
      if (generation === viewGeneration && ticket === countsGeneration) counter.value = count(value)
    }).catch(() => { if (generation === viewGeneration && ticket === countsGeneration) counter.value = null })
  }
}

function openPage(url) {
  uni.navigateTo({ url, success: () => { refreshOnReturn = true } })
}
function openTrend(item) {
  // #ifdef MP-WEIXIN
  const selection = { row: item, day: detail.value.day, reports: archive.value.reports, providers: archive.value.providers }
  uni.navigateTo({
    url: '/pages/trend/index',
    success: ({ eventChannel }) => {
      refreshCountsOnReturn = true
      eventChannel.emit('trendSelection', selection)
    },
  })
  return
  // #endif
  // #ifndef MP-WEIXIN
  const index = detail.value?.rows.indexOf(item)
  if (index == null || index < 0) return
  const code = item.current?.code || item.previous?.code || ''
  openPage('/pages/trend/index?id=' + encodeURIComponent(selectedReport.value.id) + '&index=' + index + '&code=' + encodeURIComponent(code))
  // #endif
}
onShow(() => {
  if (refreshOnReturn) {
    refreshOnReturn = false
    reload(selectedReport.value?.day)
  } else if (refreshCountsOnReturn) {
    refreshCountsOnReturn = false
    refreshCounts(viewGeneration)
  }
})

onLoad(async () => {
  if (!await restoreSession()) {
    uni.redirectTo({ url: '/pages/login/index' })
    return
  }
  await reload()
})
onUnload(() => {
  ++viewGeneration
  ++detailGeneration
  summaryActions.select(null)
})

function selectReport(event) {
  selectedIndex.value = Number(event.detail.value)
  loadDetail()
}
function openMode(nextMode) {
  status.value = ''
  accountOpen.value = false
  currentPassword.value = ''
  newPassword.value = ''
  mode.value = nextMode
}
function edit(report = null) {
  editingReport.value = report
  openMode('editor')
}
async function saved(day) {
  editingReport.value = null
  openMode('archive')
  await reload(day)
  status.value = status.value ? '报告已保存，档案刷新失败：' + status.value : '报告已保存。'
}
async function removeReport() {
  const report = selectedReport.value
  if (!report || busy.value) return
  busy.value = true
  try {
    const confirmed = await new Promise(resolve => uni.showModal({
      title: '删除报告', content: '确定删除 ' + report.day + ' 的报告及全部指标？', confirmText: '删除',
      success: result => resolve(result.confirm), fail: () => resolve(false),
    }))
    if (!confirmed) return
    await request('/api/reports?id=' + encodeURIComponent(report.id), { revision: report.revision }, 'DELETE')
    await reload()
  } catch (error) { status.value = error.message }
  finally { busy.value = false }
}
async function previewSource(source) {
  try { await previewReportFile(source) } catch (error) { status.value = error.message }
}

async function exitToLogin() {
  await clearSession()
  uni.redirectTo({ url: '/pages/login/index' })
}
async function logout() {
  if (busy.value) return
  busy.value = true
  let warning = ''
  try {
    await request('/api/auth/token', undefined, 'DELETE')
  } catch (error) {
    warning = '本机已退出，服务端撤销结果待确认。'
  } finally {
    await exitToLogin()
    if (warning) uni.showToast({ title: warning, icon: 'none', duration: 3000 })
    busy.value = false
  }
}
async function changePassword() {
  if (busy.value) return
  status.value = ''
  if (!currentPassword.value || !newPassword.value) {
    status.value = '请输入当前密码和新密码。'
    return
  }
  busy.value = true
  try {
    await request('/api/auth/password', { currentPassword: currentPassword.value, newPassword: newPassword.value }, 'POST')
    await forgetPassword(archive.value.member)
    await exitToLogin()
    uni.showToast({ title: '密码已修改，请重新登录。', icon: 'none' })
  } catch (error) {
    status.value = error.message
  } finally {
    busy.value = false
  }
}
function selectProvider(event) {
  providerIndex.value = Number(event.detail.value)
}
function confirmSummary(regenerate) {
  const name = provider.value === 'GPT' ? 'ChatGPT' : provider.value
  return new Promise(resolve => uni.showModal({
    title: '使用 ' + name + (regenerate ? ' 重新生成摘要' : ' 生成摘要'),
    content: (regenerate ? '原摘要将保留在历史记录中。' : '') + '将向所选模型发送最近两次体检日期、指标值、单位和参考范围。请确认已获档案本人同意。',
    confirmText: '同意发送',
    success: result => resolve(result.confirm),
    fail: () => resolve(false),
  }))
}
function analyze(regenerate) {
  return summaryActions.generate(regenerate, () => confirmSummary(regenerate))
}
// #ifdef H5
function openFullArchive() {
  window.location.assign('/desktop.html')
}
function printReport() { window.print() }
// #endif
</script>

<template>
  <view>
    <BrandHeader />
    <view class="workspace">
      <template v-if="mode === 'archive'">
        <view class="archive-nav">
          <text class="active-tab">体检档案</text>
          <button v-if="archive" class="client-quiet" @click="openPage('/pages/standards/index?day=' + (selectedReport?.day || '') + '&sex=' + (selectedReport?.sex || 'unknown'))">指标标准库</button>
          <button v-if="archive" class="client-quiet account-btn" :disabled="busy || loading" @click="accountOpen = !accountOpen">
            {{ archive.member }} · {{ archive.admin ? '管理员' : '普通用户' }} ⌄
          </button>
        </view>
        <view v-if="accountOpen" class="account-menu">
          <button class="client-quiet" :disabled="busy" @click="openMode('password')">修改密码</button>
          <button class="client-quiet" :disabled="busy" @click="openPage('/pages/keys/index')">个人模型密钥</button>
          <button v-if="archive.admin" class="client-quiet" :disabled="busy" @click="openPage('/pages/routes/index')">模型线路</button>
          <button v-if="archive.admin" class="client-quiet" :disabled="busy" @click="openPage('/pages/accounts/index')">账号审核</button>
          <button class="client-quiet" :disabled="busy" @click="logout">退出</button>
        </view>
        <view v-if="archive && archive.platformApproved === false" class="subpanel">
          公共模型额度未开通，仍可管理档案并使用个人模型密钥。
          <button class="client-quiet" @click="openPage('/pages/keys/index')">配置个人模型密钥</button>
        </view>
        <view v-if="archive" class="tools-panel">
          <view class="date-tools">
            <text>体检日期</text>
            <picker v-if="archive.reports.length" :range="archive.reports" range-key="day" :value="selectedIndex" :disabled="busy || loading" @change="selectReport">
              <view class="select-box">{{ selectedReport.day }}　⌄</view>
            </picker>
            <text v-else class="muted">暂无记录</text>
          </view>
          <view class="actions">
            <button class="client-primary" :disabled="loading || busy" @click="openPage('/pages/import/index')">照片 / PDF 识别录入</button>
            <button class="client-quiet" :disabled="loading || busy" @click="edit()">手动录入</button>
            <button class="client-quiet" :disabled="loading || busy || !selectedReport" @click="edit(selectedReport)">编辑报告</button>
            <button class="client-quiet" :disabled="loading || busy || !selectedReport" @click="removeReport">删除报告</button>
            <!-- #ifdef H5 -->
            <button class="client-quiet" :disabled="!detail" @click="printReport">打印报告</button>
            <button class="client-quiet" @click="openFullArchive">完整档案工具</button>
            <!-- #endif -->
          </view>
        </view>
        <view v-if="archive" class="actions record-actions">
          <button class="client-quiet" @click="openPage('/pages/history/index')">查看历史记录{{ historyCount ? '（' + historyCount + '）' : '' }}</button>
          <button class="client-quiet" @click="openPage('/pages/import/index?mode=pending')">核对未确认表单{{ pendingCount ? '（' + pendingCount + '）' : '' }}</button>
        </view>
        <MetricReport v-if="archive" ref="metricReport" :key="selectedReport?.id" :member="archive.member" :selected-report="selectedReport" :sources-by-id="sourcesById" :detail="detail" :detail-error="detailError" @retry="loadDetail" @trend="openTrend" @preview="previewSource" />
        <view v-else-if="loading" class="subpanel">正在读取体检档案…</view>
        <view v-if="archive && archive.reports.length >= 2 && archive.providers.length" class="subpanel">
          <view class="section-title">最近两次体检摘要</view>
          <view class="muted">{{ archive.reports[1].day }} 至 {{ archive.reports[0].day }}</view>
          <view class="actions summary-controls">
            <picker :range="archive.providers" :value="providerIndex" :disabled="busy || loading || summaryState.pending === 'generate'" @change="selectProvider">
              <view class="select-box">{{ archive.providers[providerIndex] }}　⌄</view>
            </picker>
            <template v-if="summaryState.checked">
              <button v-if="summaryState.historyId" class="client-quiet" :disabled="!!summaryState.pending || loading" @click="summaryActions.view()">查看历史摘要</button>
              <button class="client-primary" :disabled="!!summaryState.pending || loading" @click="analyze(!!summaryState.historyId)">{{ summaryState.historyId ? '重新生成摘要' : '生成摘要' }}</button>
            </template>
            <button v-else-if="summaryState.error" class="client-quiet" @click="summaryActions.check()">重试查询历史摘要</button>
          </view>
          <AiProgress v-if="summaryState.pending === 'generate'" kind="summary" />
          <text v-else-if="summaryState.pending === 'check' || summaryState.pending === 'view'" class="muted">{{ summaryState.pending === 'check' ? '正在查询历史摘要…' : '正在读取历史摘要…' }}</text>
          <text v-if="summaryState.error" class="auth-error">{{ summaryState.error }}</text>
          <text v-if="summaryState.summary" selectable class="summary">{{ summaryState.summary }}</text>
        </view>
      </template>
      <ReportEditor v-else-if="mode === 'editor'" :report="editingReport" @back="openMode('archive')" @saved="saved" />
      <view v-else class="password-form">
        <button class="client-quiet" :disabled="busy" @click="openMode('archive')">← 返回档案</button>
        <view class="form-title">修改密码</view>
        <label class="field"><text>当前密码</text><input class="text-input" v-model="currentPassword" password :disabled="busy" :maxlength="128" /></label>
        <label class="field"><text>新密码</text><input class="text-input" v-model="newPassword" password :disabled="busy" :maxlength="128" /></label>
        <view class="actions">
          <button class="client-primary" :disabled="busy" :loading="busy" @click="changePassword">保存新密码</button>
          <button class="client-quiet" :disabled="busy" @click="openMode('archive')">取消</button>
        </view>
      </view>
      <view v-if="status" class="status">
        <text>{{ status }}</text>
        <button v-if="mode === 'archive' && !loading" class="client-quiet" @click="reload(selectedReport && selectedReport.day)">刷新档案</button>
        <button v-if="!archive && !loading" class="client-quiet" :disabled="busy" @click="logout">退出登录</button>
      </view>
    </view>
  </view>
</template>

<style scoped>
.workspace { max-width: 960px; box-sizing: border-box; margin: 20px auto; padding: 0 10px 32px; color: #172925; }
.archive-nav, .tools-panel, .actions, .date-tools, .status, .account-menu { display: flex; align-items: center; flex-wrap: wrap; gap: 8px; }
.archive-nav { justify-content: space-between; border-bottom: 1px solid #cdd9d4; }
.active-tab { padding: 9px 12px; border-bottom: 3px solid #21685d; color: #21685d; font-weight: 700; }
.account-menu { justify-content: flex-end; padding: 5px; background: #fff; border: 1px solid #d4dfda; }
.tools-panel, .subpanel, .password-form { padding: 14px; border: 1px solid #d4dfda; background: #fff; }
.tools-panel { margin: 16px 0; border-radius: 8px; justify-content: space-between; }
.date-tools { font-size: 14px; }
.client-quiet[disabled], .client-primary[disabled] { opacity: .5; }
.account-btn { font-size: 14px; }
.select-box, .text-input { box-sizing: border-box; min-height: 38px; padding: 8px 10px; border: 1px solid #acbcb6; border-radius: 4px; background: #fff; }
.subpanel { margin-top: 16px; }
.record-actions { margin: 12px 0; }
.section-title { margin-bottom: 6px; font-size: 18px; font-weight: 700; }
.muted { color: #597168; font-size: 14px; }
.summary-controls { margin-top: 14px; }
.summary { display: block; margin-top: 14px; white-space: pre-wrap; }
.password-form { max-width: 500px; margin: 0 auto; padding: clamp(18px, 4vw, 38px); }
.form-title { margin: 16px 0; font-size: 28px; font-weight: 700; }
.field { display: flex; flex-direction: column; gap: 6px; margin-bottom: 14px; }
.text-input { height: 40px; width: 100%; }
.status { margin-top: 14px; color: #835021; }
</style>
