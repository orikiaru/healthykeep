<script setup>
import { ref } from 'vue'
import { onHide, onLoad } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import CatalogView from './CatalogView.vue'
import { backToArchive } from '../../services/navigation.js'
import { request } from '../../services/session.js'

const catalog = ref(null)
onHide(() => catalog.value?.resetPrivate())
const archive = ref(null)
const sex = ref('unknown')
const source = ref(null)
const error = ref('')
let options = {}
async function load() {
  error.value = ''
  try {
    const data = await request('/api/archive')
    const report = data.reports.find(item => (options.reportId && String(item.id) === options.reportId) || item.day === options.day)
    sex.value = report?.sex || (['unknown', 'male', 'female'].includes(options.sex) ? options.sex : data.reports[0]?.sex || 'unknown')
    const metric = options.code?.startsWith('raw/') && report?.metrics.find(item => item.code === options.code)
    source.value = data.admin && metric ? { name: metric.name, unit: metric.unit || '', sex: report.sex || 'unknown' } : null
    archive.value = data
  } catch (cause) { error.value = cause.message }
}
onLoad(query => { options = query || {}; load() })
</script>

<template>
  <view>
    <BrandHeader />
    <view class="client-main">
      <button class="client-quiet" @click="backToArchive">← 返回档案</button>
      <view class="auth-title">指标标准库</view>
      <view v-if="error" class="auth-error">{{ error }} <button class="client-quiet" @click="load">重新读取</button></view>
      <view v-else-if="!archive">正在读取标准库…</view>
      <CatalogView v-else ref="catalog" :archive="archive" :sex="sex" :rule-source="source" />
    </view>
  </view>
</template>
