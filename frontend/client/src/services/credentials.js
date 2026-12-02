// #ifdef H5
import * as browserCredentials from '../../../web/src/remember.js'
// #endif

const emptyPreference = () => ({ mode: 'account', username: '', password: '' })

function wechatStorage(method, options) {
  // #ifdef MP-WEIXIN
  return new Promise(resolve => {
    const timer = setTimeout(() => resolve(null), 1500)
    function finish(result) { clearTimeout(timer); resolve(result) }
    try {
      wx[method]({ ...options, success: finish, fail: () => finish(null), complete: () => finish(null) })
    } catch { finish(null) }
  })
  // #endif
}

export function canRememberPassword() {
  // #ifdef H5
  return Boolean(globalThis.crypto?.subtle && globalThis.indexedDB)
  // #endif
  // #ifdef MP-WEIXIN
  return Boolean(wx.canIUse('setStorage.object.encrypt') && wx.canIUse('getStorage.object.encrypt'))
  // #endif
  return false
}

export async function readPreference() {
  // #ifdef H5
  return browserCredentials.loadRemembered()
  // #endif
  const preference = uni.getStorageSync('loginPreference')
  if (!preference || preference.mode === 'none') return { ...emptyPreference(), mode: preference?.mode || 'account' }
  const username = preference.username || ''
  if (preference.mode === 'password' && canRememberPassword()) {
    const record = await wechatStorage('getStorage', { key: 'loginPassword', encrypt: true })
    if (typeof record?.data === 'string') return { mode: 'both', username, password: record.data }
  }
  return { mode: 'account', username, password: '' }
}

export async function writePreference(mode, username, password) {
  // #ifdef H5
  return browserCredentials.saveRemembered(mode, username, password)
  // #endif
  // Persist the downgraded preference before changing the sensitive record.
  uni.setStorageSync('loginPreference', { mode: mode === 'none' ? 'none' : 'username', username: mode === 'none' ? '' : username })
  // #ifdef MP-WEIXIN
  await wechatStorage('removeStorage', { key: 'loginPassword' })
  if (mode === 'both' && canRememberPassword()) {
    const saved = await wechatStorage('setStorage', { key: 'loginPassword', data: password, encrypt: true })
    if (saved) {
      uni.setStorageSync('loginPreference', { mode: 'password', username })
      return ''
    }
  }
  // #endif
  return mode === 'both' ? '无法安全保存密码，已选择只记账号。' : ''
}

export async function forgetPassword(username) {
  // #ifdef H5
  return browserCredentials.clearRememberedPassword(username)
  // #endif
  const preference = uni.getStorageSync('loginPreference')
  if (preference?.mode === 'password') uni.setStorageSync('loginPreference', { mode: 'username', username })
  // #ifdef MP-WEIXIN
  await wechatStorage('removeStorage', { key: 'loginPassword' })
  // #endif
}

export async function readToken() {
  // #ifdef H5
  return browserCredentials.loadToken()
  // #endif
  // #ifdef MP-WEIXIN
  if (canRememberPassword()) {
    const record = await wechatStorage('getStorage', { key: 'loginSession', encrypt: true })
    if (typeof record?.data === 'string') return record.data
  }
  // #endif
  return ''
}

export async function writeToken(token) {
  // #ifdef H5
  return browserCredentials.saveToken(token)
  // #endif
  // #ifdef MP-WEIXIN
  if (canRememberPassword() && await wechatStorage('setStorage', { key: 'loginSession', data: token, encrypt: true })) return ''
  // #endif
  return '本次已登录，关闭应用后需要重新登录。'
}

export async function removeToken() {
  // #ifdef H5
  return browserCredentials.clearToken()
  // #endif
  // #ifdef MP-WEIXIN
  uni.removeStorageSync('memberAccess')
  await wechatStorage('removeStorage', { key: 'loginSession' })
  // #endif
}
