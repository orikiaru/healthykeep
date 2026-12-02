<template>
  <view>
    <BrandHeader />
    <view class="client-main">
      <TrendView v-if="row" :row="row" :reports="reports" :day="day" :providers="providers" @back="backToArchive" />
      <view v-else class="auth-panel">
        <text>{{ error || '正在读取指标历史…' }}</text>
        <button v-if="error" class="client-quiet" @click="backToArchive">返回档案</button>
      </view>
    </view>
  </view>
</template>

<script setup>
import { getCurrentInstance, ref } from 'vue'
import { onLoad } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import TrendView from '../archive/TrendView.vue'
import { request } from '../../services/session.js'
import { backToArchive } from '../../services/navigation.js'
const row = ref(null), reports = ref([]), providers = ref([]), day = ref(''), error = ref('')
// #ifdef MP-WEIXIN
const page = getCurrentInstance().proxy
// #endif

onLoad(async options => {
  try {
    // #ifdef MP-WEIXIN
    if (!options.id) {
      const channel = page.getOpenerEventChannel()
      if (!channel?.once) throw Error('请从体检档案选择要查看的指标。')
      channel.once('trendSelection', selection => {
        day.value = selection.day
        reports.value = selection.reports
        providers.value = selection.providers
        row.value = selection.row
      })
      return
    }
    // #endif
    if (!options.id || !/^\d+$/.test(options.index || '')) throw Error('请选择要查看的指标。')
    const [archive, detail] = await Promise.all([
      request('/api/archive'), request('/api/report?id=' + encodeURIComponent(options.id)),
    ])
    const rows = detail.rows || []
    let selectedRow = rows[Number(options.index)]
    if (options.code) {
      const codeOf = item => item?.current?.code || item?.previous?.code
      const matches = item => codeOf(item) === options.code || (codeOf(item) && encodeURIComponent(codeOf(item)) === options.code)
      if (!matches(selectedRow)) selectedRow = rows.find(matches)
    }
    if (!selectedRow) {
      throw Error('报告已更新，请返回档案重新选择指标。')
    }
    day.value = detail.day
    reports.value = archive.reports
    providers.value = archive.providers
    row.value = selectedRow
  } catch (failure) { error.value = failure.message }
})
</script>
