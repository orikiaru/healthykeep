<template>
  <view><BrandHeader /><view class="client-main"><view class="auth-panel">
    <button class="client-quiet" @click="backToArchive">← 返回档案</button>
    <view class="auth-title">{{ gateway ? '公共模型密钥' : '个人模型密钥' }}</view>
    <view v-if="admin" class="auth-actions">
      <button class="client-quiet" :disabled="busy || !gateway" @click="setGateway(false)">个人模型密钥</button>
      <button class="client-quiet" :disabled="busy || gateway" @click="setGateway(true)">公共模型密钥</button>
    </view>
    <text v-if="gateway" class="auth-note">公共模型密钥由平台支付，用于已批准账号的公共额度。</text>
    <template v-if="secure && routes.length">
      <text class="auth-label">提供商</text>
      <picker :range="labels" :value="index" :disabled="busy" @change="selectProvider"><view class="auth-picker">{{ labels[index] }}　⌄</view></picker>
      <text v-if="configured !== null" class="auth-note">{{ gateway ? (configured ? '已配置公共模型密钥。' : '尚未配置公共模型密钥。') : configured ? '已配置个人密钥，本线路优先使用。' : platformApproved ? '尚未配置个人密钥；如果平台提供此线路，调用将使用平台额度。' : '尚未配置个人密钥，公共模型额度未开通；配置个人密钥后可使用该线路。' }}</text>
      <label><text class="auth-label">{{ gateway ? '公共 API key' : '个人 API key' }}</text><input class="auth-input" v-model="secret" password :maxlength="2048" :disabled="busy" /></label>
      <view class="auth-actions">
        <button class="client-primary" :disabled="busy || configured === null || !secret" @click="save">保存密钥</button>
        <button v-if="configured" class="client-quiet" :disabled="busy" @click="revoke">{{ gateway ? '撤销公共密钥' : '撤销个人密钥' }}</button>
      </view>
    </template>
    <text v-else class="auth-note">{{ secure ? '当前没有可管理的模型线路。' : '请通过 HTTPS 入口管理个人密钥。' }}</text>
    <text v-if="message" class="auth-note">{{ message }}</text>
  </view></view></view>
</template>

<script setup>
import { computed, ref } from 'vue'
import { onLoad, onUnload } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import { backToArchive } from '../../services/navigation.js'
import { request } from '../../services/session.js'
import { secureOrigin, createNonce } from '../../services/secure-random.js'
import { sealProviderKey } from '../../services/key-envelope.mjs'
const secure = secureOrigin()
const routes = ref(['DeepSeek', 'GPT']), index = ref(0), configured = ref(null)
const labels = computed(() => routes.value.map(key => key === 'GPT' ? 'ChatGPT (OpenAI API)' : key))
const secret = ref(''), busy = ref(false), message = ref(''), platformApproved = ref(true), admin = ref(false), gateway = ref(false)
const url = () => (gateway.value ? '/api/admin/model-key?provider=' : '/api/account/model-key?provider=') + encodeURIComponent(routes.value[index.value])
let revision = 0

async function check() {
  const version = ++revision
  configured.value = null
  secret.value = message.value = ''
  try {
    const response = await request(url())
    if (revision === version) configured.value = response.configured
  } catch (error) { if (revision === version) message.value = error.message }
}
onLoad(async () => {
  if (!secure) return
  try {
    const archive = await request('/api/archive')
    admin.value = archive.admin === true
    platformApproved.value = archive.platformApproved !== false
    routes.value = Array.isArray(archive.keyProviders) ? archive.keyProviders : Array.from(new Set([...(archive.providers || []), 'DeepSeek', 'GPT']))
    if (routes.value.length) await check()
  } catch (error) { message.value = error.message }
})
onUnload(() => { revision++; secret.value = '' })
function setGateway(value) { if (busy.value || !admin.value || gateway.value === value) return; gateway.value = value; check() }
function selectProvider(event) { index.value = Number(event.detail.value); check() }
async function save() {
  if (busy.value || !secret.value || configured.value === null) return
  busy.value = true
  const provider = routes.value[index.value], path = url(), version = revision, isGateway = gateway.value
  const input = secret.value
  secret.value = message.value = ''
  try {
    const nonce = await createNonce()
    const key = await request(path, undefined, 'POST')
    if (version !== revision) return
    const envelope = sealProviderKey(key.uploadKey, isGateway ? 'gateway:' + provider : provider, input, nonce)
    configured.value = (await request(path, { version:key.version, envelope }, 'PUT')).configured
    message.value = isGateway ? '已保存公共模型密钥。' : '已保存个人密钥。'
  } catch (error) { message.value = error.message }
  finally { busy.value = false }
}
async function revoke() {
  if (busy.value) return
  busy.value = true
  secret.value = ''
  try { configured.value = (await request(url(), undefined, 'DELETE')).configured; message.value = gateway.value ? '已撤销公共模型密钥。' : '已撤销个人密钥。' }
  catch (error) { message.value = error.message }
  finally { busy.value = false }
}
</script>

<style scoped>
.auth-title { margin-top: 16px; }
.auth-picker { min-height: 42px; padding: 0 12px; line-height: 42px; border: 1px solid #acbcb6; border-radius: 4px; }
</style>
