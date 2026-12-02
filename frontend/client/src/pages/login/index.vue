<template>
  <view>
    <BrandHeader />
    <view class="client-main">
      <view class="auth-panel">
        <form class="login-form" @submit="submit">
          <text class="auth-title">{{ registering ? '注册账号' : '登录家庭档案' }}</text>
          <label class="login-field"><text class="auth-label">账号</text><input v-model="username" class="auth-input" maxlength="80" @input="beginEditing" /></label>
          <label class="login-field"><text class="auth-label">密码</text><input v-model="password" class="auth-input" password maxlength="128" confirm-type="done" @input="beginEditing" @confirm="submit" /></label>
          <text v-if="registering" class="auth-note">注册后请等待管理员审批；获批后可使用档案和个人密钥，公共额度由管理员决定。</text>
          <picker v-else :range="memoryOptions" range-key="label" :value="memoryIndex" @change="changeMemory">
            <view class="memory"><text>本机登录偏好</text><text>{{ memoryOptions[memoryIndex].label }} ⌄</text></view>
          </picker>
          <view class="auth-actions">
            <button class="client-primary" form-type="submit" :disabled="busy">{{ registering ? '提交注册' : '登录' }}</button>
            <button class="client-quiet" :disabled="busy" @click="switchMode">{{ registering ? '返回登录' : '注册账号' }}</button>
          </view>
          <text v-if="message" class="auth-error">{{ message }}</text>
        </form>
      </view>
    </view>
  </view>
</template>

<script setup>
import { ref, computed } from 'vue'
import { onLoad, onUnload } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import { canRememberPassword, readPreference, writePreference, forgetPassword } from '../../services/credentials.js'
import { request, restoreSession, setSession } from '../../services/session.js'

const username = ref(''), password = ref(''), mode = ref('account')
const busy = ref(false), registering = ref(false), message = ref('')
let acceptSavedState = true
const memoryOptions = [
  { value: 'account', label: '只记账号' },
  ...(canRememberPassword() ? [{ value: 'both', label: '记住账号和密码' }] : []),
  { value: 'none', label: '不保存' }
]
const memoryIndex = computed(() => Math.max(0, memoryOptions.findIndex(option => option.value === mode.value)))
const enterArchive = () => uni.redirectTo({ url: '/pages/archive/index' })

function beginEditing() { acceptSavedState = false }
onUnload(beginEditing)

onLoad(query => {
  if (query?.expired) message.value = '登录已过期，请重新登录。'
  void restoreSession().then(loggedIn => {
    if (loggedIn && acceptSavedState) { beginEditing(); enterArchive() }
  }).catch(() => { /* The form is available for manual login. */ })
  void readPreference().then(preference => {
    if (!acceptSavedState) return
    mode.value = preference.mode
    username.value = preference.username
    password.value = preference.password
    if (!message.value) message.value = preference.warning || ''
  }).catch(() => {
    if (acceptSavedState && !message.value) message.value = '无法读取本机登录偏好，可以手动登录。'
  })
})

async function changeMemory(event) {
  beginEditing()
  mode.value = memoryOptions[Number(event.detail.value)].value
  if (mode.value !== 'both') await forgetPassword(username.value)
}

function switchMode() {
  beginEditing()
  registering.value = !registering.value
  password.value = message.value = ''
}

async function submit() {
  if (busy.value) return
  beginEditing()
  const credentials = { username: username.value.trim(), password: password.value }
  if (!credentials.username || !credentials.password) { message.value = '请输入账号和密码。'; return }
  busy.value = true
  message.value = ''
  try {
    if (registering.value) {
      await request('/api/auth/register', credentials)
      switchMode()
      message.value = '注册申请已提交，请等待管理员审批后登录。'
      return
    }
    const session = await request('/api/auth/token', credentials)
    const sessionWarning = await setSession(session.token)
    let warning = ''
    try {
      warning = await writePreference(mode.value, credentials.username, credentials.password)
    } catch { warning = '本机无法保存登录偏好。' }
    password.value = ''
    enterArchive()
    if (sessionWarning || warning) uni.showToast({ title: [sessionWarning, warning].filter(Boolean).join(' '), icon: 'none' })
  } catch (failure) {
    message.value = failure.message
  } finally {
    busy.value = false
  }
}
</script>

<style scoped>
.login-form, .login-field { display: block; width: 100%; }
.memory { display: flex; align-items: center; gap: 10px; min-height: 44px; margin-top: 10px; color: #597168; }
</style>
