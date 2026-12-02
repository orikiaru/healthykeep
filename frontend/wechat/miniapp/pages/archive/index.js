const { apiOrigin } = require('../../config')
let nextRow = 0
const errorMessage = data => {
  if (typeof data === 'string') {
    try { const parsed = JSON.parse(data); return typeof parsed?.error === 'string' ? parsed.error : data } catch { return data }
  }
  return typeof data?.error === 'string' ? data.error : ''
}
const blank = () => ({ rowKey: ++nextRow, name: '', value: '', unit: '', reference: '' })
const today = () => {
  const d = new Date()
  return [d.getFullYear(), d.getMonth() + 1, d.getDate()].map(n => String(n).padStart(2, '0')).join('-')
}

Page({
  data: { username: '', password: '', remember: 'username', retrySession: false, registering: false, changingPassword: false, currentPassword: '', newPassword: '', member: '', reports: [], comparison: [], summary: '', error: '',
    editing: false, busy: false, fields: [
      {key:'name', label:'项目名'}, {key:'value', label:'报告原值'}, {key:'unit', label:'单位'},
      {key:'reference', label:'参考范围'}
    ] },
  onLoad() {
    wx.removeStorageSync('memberAccess')
    this.access = ''
    this.rememberRevision = 0
    this.sessionRevision = 0
    this.restoreRemembered()
    this.restoreSession()
  },
  async restoreSession() {
    if (!this.canEncrypt()) return
    const revision = this.sessionRevision
    const token = await new Promise(resolve => wx.getStorage({ key: 'loginSession', encrypt: true, success: r => resolve(r.data), fail: () => resolve(null) }))
    if (revision !== this.sessionRevision || typeof token !== 'string' || !token || this.access) return
    this.access = token
    await this.retryRestoredSession()
  },
  async retryRestoredSession() {
    if (!this.access || this.data.busy) return
    this.setData({ busy: true, error: '', retrySession: false })
    try { await this.refresh() }
    catch (e) { if (this.access) this.setData({ retrySession: true, error: e.message }) }
    finally { this.setData({ busy: false }) }
  },
  async saveSession(token) {
    if (!this.canEncrypt()) return
    await new Promise(resolve => wx.setStorage({ key: 'loginSession', data: token, encrypt: true, complete: resolve }))
  },
  async restoreRemembered() {
    const revision = this.rememberRevision
    const read = (key, encrypt = false) => new Promise(resolve => wx.getStorage({ key, encrypt, success: r => resolve(r.data), fail: () => resolve(null) }))
    const saved = await read('loginPreference')
    if (revision !== this.rememberRevision || !saved || !['none', 'username', 'password'].includes(saved.mode)) return
    const mode = saved.mode === 'password' && !this.canEncrypt() ? 'username' : saved.mode
    this.setData({ remember: mode, username: mode === 'none' ? '' : (saved.username || '') })
    if (mode === 'password') {
      const password = await read('loginPassword', true)
      if (revision === this.rememberRevision && typeof password === 'string') this.setData({ password })
    }
  },
  canEncrypt() { return !!(wx.canIUse && wx.canIUse('setStorage.object.encrypt') && wx.canIUse('getStorage.object.encrypt')) },
  removeRememberedPassword() { return new Promise(resolve => wx.removeStorage({ key: 'loginPassword', complete: resolve })) },
  async saveRemembered(credentials, mode) {
    await this.removeRememberedPassword()
    if (mode === 'password' && !this.canEncrypt()) { mode = 'username'; this.setData({ remember: mode }) }
    if (mode === 'password') {
      const saved = await new Promise(resolve => wx.setStorage({ key: 'loginPassword', data: credentials.password, encrypt: true, success: () => resolve(true), fail: () => resolve(false) }))
      if (!saved) { mode = 'username'; this.setData({ remember: mode }); await this.removeRememberedPassword() }
    }
    await new Promise(resolve => wx.setStorage({ key: 'loginPreference', data: { mode, username: mode === 'none' ? '' : credentials.username }, complete: resolve }))
  },
  changeRemember(e) {
    ++this.rememberRevision
    let mode = e.detail.value
    if (mode === 'password' && !this.canEncrypt()) { mode = 'username'; this.setData({ error: '当前微信版本不支持加密保存密码，已选择只记账号。' }) }
    this.setData({ remember: mode })
    if (mode !== 'password') this.removeRememberedPassword()
  },
  clearSession() {
    ++this.sessionRevision
    this.access = ''
    wx.removeStorageSync('memberAccess')
    wx.removeStorage({ key: 'loginSession' })
    this.setData({ retrySession: false, member: '', password: '', reports: [], comparison: [], summary: '',
      editing: false, changingPassword: false, currentPassword: '', newPassword: '', metrics: [], providers: [], id: null, revision: null, day: '', error: '' })
  },
  api(path, method = 'GET', data) {
    const base = apiOrigin()
    if (!base) return Promise.reject(new Error('真机档案服务暂未开放，请待域名配置完成后再试。'))
    return new Promise((resolve, reject) => wx.request({
      url: base + path, method, data,
      header: { Authorization: 'Bearer ' + this.access },
      success: r => {
        if (r.statusCode >= 200 && r.statusCode < 300) return resolve(r.data)
        const modelError = Object.keys(r.header || {}).some(name => name.toLowerCase() === 'x-healthykeep-model-error')
        if (r.statusCode === 401 && !modelError && this.access && path !== '/api/auth/token') {
          this.clearSession()
          return reject(new Error('登录已过期，请重新登录'))
        }
        reject(new Error(errorMessage(r.data).trim() || '请求失败，请稍后再试'))
      },
      fail: () => reject(new Error('无法连接档案服务，请检查网络后重试'))
    }))
  },
  async run(action) {
    if (this.data.busy) return
    this.setData({ busy: true, error: '' })
    try { await action() } catch (e) { this.setData({ error: e.message }) }
    finally { this.setData({ busy: false }) }
  },
  async refresh() {
    const archive = await this.api('/api/archive')
    this.setData(Object.assign({}, archive, { providerIndex: 0, summary: '', editing: false }))
  },
  enterUsername(e) { ++this.rememberRevision; this.setData({ username: e.detail.value.trim() }) },
  enterPassword(e) { ++this.rememberRevision; this.setData({ password: e.detail.value }) },
  toggleRegister() { this.setData({ registering: !this.data.registering, password: '', error: '' }) },
  login() {
    this.run(async () => {
      const credentials = { username: this.data.username.trim(), password: this.data.password }
      if (!credentials.username || !credentials.password) throw new Error('请输入账号和密码')
      if (this.data.registering) {
        await this.api('/api/auth/register', 'POST', credentials)
        this.setData({ password: '', registering: false, error: '注册成功，请等待管理员审核后登录。' })
        return
      }
      ++this.sessionRevision
      const session = await this.api('/api/auth/token', 'POST', credentials)
      this.access = session.token
      await this.saveSession(session.token)
      await this.saveRemembered(credentials, this.data.remember)
      this.setData({ password: '' })
      try { await this.refresh() } catch (e) { if (this.access) this.setData({ retrySession: true }); throw e }
    })
  },
  logout() {
    this.run(async () => {
      let warning = ''
      try { await this.api('/api/auth/token', 'DELETE') }
      catch (e) { warning = '退出时未能确认令牌撤销：' + e.message }
      this.clearSession()
      await this.restoreRemembered()
      this.setData({ error: warning })
    })
  },
  openPassword() { this.setData({ changingPassword: true, error: '' }) },
  cancelPassword() { this.setData({ changingPassword: false, currentPassword: '', newPassword: '', error: '' }) },
  enterCurrentPassword(e) { this.setData({ currentPassword: e.detail.value }) },
  enterNewPassword(e) { this.setData({ newPassword: e.detail.value }) },
  changePassword() {
    this.run(async () => {
      const { currentPassword, newPassword } = this.data
      if (!currentPassword || !newPassword) throw new Error('请输入当前密码和新密码')
      await this.api('/api/auth/password', 'POST', { currentPassword, newPassword })
      await this.removeRememberedPassword()
      this.clearSession()
      this.setData({ error: '密码已修改，请重新登录。' })
    })
  },
  edit(e) {
    const report = this.data.reports[e.currentTarget.dataset.index]
    this.setData({ editing: true, id: report ? report.id : null, revision: report ? report.revision : null,
      day: report ? report.day : today(), metrics: report ? report.metrics.map(m => Object.assign({}, m, { rowKey: ++nextRow })) : [blank()], error: '' })
  },
  cancel() { this.setData({ editing: false, error: '' }) },
  returnHome() {
    this.setData({ editing: false, changingPassword: false, currentPassword: '', newPassword: '', metrics: [], id: null, revision: null, error: '' })
  },
  setDay(e) { this.setData({ day: e.detail.value }) },
  metricInput(e) {
    const { index, field } = e.currentTarget.dataset
    this.setData({ ['metrics[' + index + '].' + field]: e.detail.value })
  },
  add() { this.setData({ metrics: this.data.metrics.concat(blank()) }) },
  remove(e) { this.setData({ metrics: this.data.metrics.filter((_, i) => i !== e.currentTarget.dataset.index) }) },
  save() {
    this.run(async () => {
      const { day, metrics, id, revision } = this.data
      await this.api('/api/reports' + (id ? '?id=' + id : ''), id ? 'PUT' : 'POST', { day, metrics, revision })
      await this.refresh()
    })
  },
  selectProvider(e) { this.setData({ providerIndex: Number(e.detail.value), summary: '' }) },
  analyze() {
    this.run(async () => {
      const provider = this.data.providers[this.data.providerIndex]
      const choice = await new Promise(resolve => wx.showModal({ title: '使用 ' + provider + ' 生成摘要',
        content: '将向所选模型服务发送最近两次体检日期、指标值、单位和参考范围。请确认已获档案本人同意。',
        confirmText: '同意发送', success: resolve, fail: () => resolve({ confirm: false }) }))
      if (!choice.confirm) return
      const result = await this.api('/api/summary', 'POST', { provider, consent: true })
      this.setData({ summary: result.summary })
    })
  }
})
