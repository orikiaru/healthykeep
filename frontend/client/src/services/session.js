import { sourceReadPath } from './report-files-types.js'
import { basicRequestTimeout, deviceOrigin, isBasicRequest } from './origin.mjs'
import { readToken, writeToken, removeToken } from './credentials.js'
// #ifdef H5
import { readRecognition } from '../../../web/src/recognition-stream.js'
// #endif
export { forgetPassword } from './credentials.js'

let token = ''
let revision = 0
let restored = false

function apiOrigin() {
  const configured = import.meta.env.VITE_API_BASE_URL || ''
  // #ifdef H5
  return configured ? deviceOrigin(configured) : ''
  // #endif
  // #ifdef MP-WEIXIN
  const device = wx.getDeviceInfo ? wx.getDeviceInfo() : wx.getSystemInfoSync()
  return deviceOrigin(configured, device.platform, wx.getAccountInfoSync().miniProgram.envVersion)
  // #endif
  return deviceOrigin(configured)
}

export async function restoreSession() {
  if (!restored) {
    const version = revision
    const saved = await readToken()
    if (version === revision) {
      token = saved || ''
      restored = true
    }
  }
  return Boolean(token)
}

export function setSession(value) {
  if (typeof value !== 'string' || !value) throw Error('档案服务未返回登录凭据')
  revision++
  token = value
  restored = true
  return writeToken(value)
}

export function clearSession() {
  revision++
  restored = true
  token = ''
  return removeToken()
}

function errorText(data) {
  if (typeof data === 'string') {
    try { return errorText(JSON.parse(data)) || data } catch { return data.trim() }
  }
  return typeof data?.error === 'string' ? data.error : data?.error?.message || ''
}

export async function request(path, body, method = body === undefined ? 'GET' : 'POST', options = {}) {
  const anonymous = method === 'POST' && (path === '/api/auth/token' || path === '/api/auth/register')
  if (!anonymous) await restoreSession()
  const origin = apiOrigin()
  const timeout = options.timeout || (isBasicRequest(path) ? basicRequestTimeout : 240000)
  const sentToken = anonymous ? '' : token
  const header = { ...options.headers, ...(sentToken ? { Authorization: 'Bearer ' + sentToken } : {}) }
  // #ifdef H5
  if (options.onProgress) {
    const controller = new AbortController()
    const timer = setTimeout(() => controller.abort(), timeout)
    try {
      const jsonBody = body && Object.prototype.toString.call(body) === '[object Object]'
      const result = await fetch(origin + path, {
        method, body: jsonBody ? JSON.stringify(body) : body, headers: { ...header, ...(jsonBody ? { 'Content-Type': 'application/json' } : {}), Accept: 'text/event-stream' }, cache: 'no-store', signal: controller.signal,
      })
      if (!result.ok) return rejectResponse(path, sentToken, {
        statusCode: result.status, header: Object.fromEntries(result.headers), data: await result.text(),
      })
      if (result.headers.get('Content-Type')?.startsWith('text/event-stream')) return await readRecognition(result, options.onProgress)
      return await result.json()
    } finally { clearTimeout(timer) }
  }
  // #endif
  const response = await new Promise((resolve, reject) => uni.request({
    url: origin + path, method, data: body, timeout,
    responseType: options.responseType || 'text',
    header,
    success: resolve, fail: error => reject(Error(
      /timeout/i.test(error.errMsg || '') ? '档案服务连接超时，请检查网络后重试。' : '无法连接档案服务，请检查网络和本包的接口地址后重试。'
    ))
  }))
  if (response.statusCode >= 200 && response.statusCode < 300) {
    if (options.responseType !== 'arraybuffer' && typeof response.data === 'string' && response.data.length) {
      try { return JSON.parse(response.data) }
      catch { throw Error('档案服务返回的数据格式异常，请重试。') }
    }
    return response.data || {}
  }
  return rejectResponse(path, sentToken, response)
}

async function rejectResponse(path, sentToken, response) {
  const headers = Object.fromEntries(Object.entries(response.header || {}).map(([name, value]) => [name.toLowerCase(), value]))
  const modelError = 'x-healthykeep-model-error' in headers
  if (response.statusCode === 401 && sentToken && sentToken === token && !modelError && path !== '/api/auth/token') {
    await clearSession()
    uni.redirectTo({ url: '/pages/login/index?expired=1' })
    throw Error('登录已过期，请重新登录。')
  }
  const failure = Error(errorText(response.data) || '请求失败，请稍后再试。')
  failure.status = response.statusCode
  if (failure.status === 503 && String(headers['x-healthykeep-import-busy']) === '1') {
    failure.importRetrySeconds = Math.max(1, Math.min(30, Number(headers['retry-after']) || 2))
  }
  throw failure
}

export async function downloadSource(id, page) {
  await restoreSession()
  const path = sourceReadPath(id, page)
  const url = apiOrigin() + path
  const sentToken = token
  const response = await new Promise((resolve, reject) => uni.downloadFile({
    url, header: sentToken ? { Authorization: 'Bearer ' + sentToken } : {},
    success: resolve, fail: () => reject(Error('无法下载报告原件，请重试。')),
  }))
  if (response.statusCode === 200 && response.tempFilePath) return response.tempFilePath
  return rejectResponse(path, sentToken, response)
}
