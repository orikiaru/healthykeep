<template>
  <view><BrandHeader /><view class="client-main"><view class="auth-panel">
    <button class="client-quiet" @click="backToArchive">← 返回档案</button>
    <view class="auth-title">账号审核</view>
    <text class="auth-note">批准可使用公共额度；仅开通服务可登录、管理档案和个人密钥，不使用公共额度；停用后不能登录。</text>
    <text v-if="message" class="auth-note">{{ message }}</text>
    <view v-for="account in accounts" :key="account.id" class="account-row">
      <text>{{ account.username }} · {{ statuses[account.status] || account.status }}</text>
      <view v-if="!account.admin" class="auth-actions">
        <button v-if="account.status !== 'approved'" class="client-primary" :disabled="busy" @click="review(account.id, 'approved')">批准</button>
        <button v-if="account.status !== 'service_only'" class="client-quiet" :disabled="busy" @click="review(account.id, 'service_only')">仅开通服务</button>
        <button v-if="account.status !== 'rejected'" class="client-quiet" :disabled="busy" @click="review(account.id, 'rejected')">停用</button>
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
const statuses = { pending: '待审批', approved: '已批准', service_only: '仅服务', rejected: '已停用' }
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
