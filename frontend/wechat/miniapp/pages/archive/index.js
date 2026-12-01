const { base } = require('../../config')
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
  data: { token: '', member: '', reports: [], comparison: [], summary: '', error: '',
    editing: false, busy: false, fields: [
      {key:'name', label:'项目名'}, {key:'value', label:'报告原值'}, {key:'unit', label:'单位'},
      {key:'reference', label:'参考范围'}
    ] },
  onLoad() {
    this.access = wx.getStorageSync('memberAccess')
    if (this.access) this.run(() => this.refresh())
  },
  api(path, method = 'GET', data) {
    return new Promise((resolve, reject) => wx.request({
      url: base + path, method, data,
      header: { Authorization: 'Bearer ' + this.access },
      success: r => {
        if (r.statusCode === 401) this.logout()
        if (r.statusCode >= 200 && r.statusCode < 300) resolve(r.data)
        else reject(new Error(errorMessage(r.data).trim() || '请求失败，请稍后再试'))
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
    this.setData({ ...archive, providerIndex: 0, summary: '', editing: false })
  },
  enterToken(e) { this.setData({ token: e.detail.value.trim() }) },
  login() {
    this.run(async () => {
      this.access = this.data.token || this.access
      await this.refresh()
      wx.setStorageSync('memberAccess', this.access)
      this.setData({ token: '' })
    })
  },
  logout() {
    wx.removeStorageSync('memberAccess')
    this.access = ''
    this.setData({ member: '', token: '', reports: [], comparison: [], summary: '',
      editing: false, metrics: [], error: '' })
  },
  edit(e) {
    const report = this.data.reports[e.currentTarget.dataset.index]
    this.setData({ editing: true, id: report ? report.id : null, revision: report ? report.revision : null,
      day: report ? report.day : today(), metrics: report ? report.metrics.map(m => ({...m, rowKey: ++nextRow})) : [blank()], error: '' })
  },
  cancel() { this.setData({ editing: false, error: '' }) },
  setDay(e) { this.setData({ day: e.detail.value }) },
  metricInput(e) {
    const { index, field } = e.currentTarget.dataset
    this.setData({ ['metrics[' + index + '].' + field]: e.detail.value })
  },
  add() { this.setData({ metrics: [...this.data.metrics, blank()] }) },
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
