<template>
  <view><BrandHeader /><view class="client-main"><view class="auth-panel">
    <button class="client-quiet" @click="backToArchive">← 返回档案</button>
    <view class="auth-title">账号审核</view>
    <text v-if="message" class="auth-note">{{ message }}</text>
    <view v-for="account in accounts" :key="account.id" class="account-row">
      <text>{{ account.username }} · {{ statuses[account.status] || account.status }}</text>
      <view v-if="account.status === 'pending'" class="auth-actions">
        <button class="client-primary" :disabled="busy" @click="review(account.id, 'approved')">通过</button>
        <button class="client-quiet" :disabled="busy" @click="review(account.id, 'rejected')">拒绝</button>
      </view>
    </view>
  </view></view></view>
</template>

<script setup>
import { ref } from 'vue'
import { onLoad } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import { backToArchive } from '../../services/navigation.js'
import { request } from '../../services/session.js'
const statuses = { pending: '待审核', approved: '已通过', rejected: '已拒绝' }
const accounts = ref([]), busy = ref(false), message = ref('')
async function load() {
  const response = await request('/api/admin/accounts')
  accounts.value = response.accounts
  message.value = accounts.value.length ? '' : '暂无账号。'
}
onLoad(async () => {
  try { await load() } catch (error) { message.value = error.message }
})
async function review(id, status) {
  if (busy.value) return
  busy.value = true
  try { await request('/api/admin/review', { id, status }); await load() }
  catch (error) { message.value = error.message }
  finally { busy.value = false }
}
</script>

<style scoped>
.auth-title { margin-top: 16px; }
.account-row { padding: 14px 0; border-bottom: 1px solid #d4dfda; }
.auth-actions { margin-top: 8px; }
</style>
