import assert from 'node:assert/strict'
import { createRequire } from 'node:module'
import { fileURLToPath } from 'node:url'
import { test } from 'node:test'
import { preview } from 'vite'

const require = createRequire(import.meta.url)
const metric = value => ({ code: '模拟/指标%', name: '模拟指标', value, parsed: {kind:'number', number:Number(value)}, unit: 'U', reference: '1～8' })

test('本地会话读取未返回时，表单可见并能手动登录', async () => {
  const server = await preview({ root:fileURLToPath(new URL('../', import.meta.url)), configFile:false, logLevel:'error', preview:{host:'127.0.0.1',port:0} })
  const browser = await require('playwright').chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined})
  const page = await browser.newPage()
  let logins = 0
  try {
    await page.addInitScript(() => {
      const open = IDBFactory.prototype.open
      let held = false
      IDBFactory.prototype.open = function(name, ...args) {
        if (name !== 'healthykeep.credentials' || held) return open.call(this,name,...args)
        held = true
        return new EventTarget() // The first read never reports success or failure.
      }
    })
    await page.route('**/api/**', async route => {
      const req = route.request(), path = new URL(req.url()).pathname
      if (path === '/api/auth/token') {
        ++logins
        assert.equal(req.headers().authorization, undefined)
        return route.fulfill({json:{token:'synthetic-new-session'}})
      }
      if (path === '/api/archive') {
        assert.equal(req.headers().authorization,'Bearer synthetic-new-session')
        return route.fulfill({json:{member:'合成账号',reports:[],providers:[],platformApproved:false,keyProviders:['DeepSeek','GPT']}})
      }
      return route.fulfill({json:{entries:[],sources:[]}})
    })
    await page.goto('http://127.0.0.1:' + server.httpServer.address().port + '/#/pages/login/index')
    await page.locator('input:not([type=password])').fill('合成账号')
    await page.locator('input[type=password]').fill('fixture-password')
    await page.getByText('登录',{exact:true}).click()
    await page.getByText('手动录入',{exact:true}).waitFor({timeout:5000})
    await page.getByText('配置个人模型密钥',{exact:true}).waitFor()
    assert.equal(await page.getByText('生成摘要',{exact:true}).count(), 0)
    assert.equal(logins, 1)
  } finally { await browser.close(); await server.close() }
})

test('默认入口使用共享页面，指标分析须同意，历史详情按需读取，编辑和桌面工具沿用同一登录', async () => {
  const server = await preview({ root: fileURLToPath(new URL('../', import.meta.url)), configFile: false, logLevel: 'error', preview: { host: '127.0.0.1', port: 0 } })
  const origin = 'http://127.0.0.1:' + server.httpServer.address().port
  const browser = await require('playwright').chromium.launch({ channel: process.env.HK_BROWSER_CHANNEL || undefined })
  const page = await browser.newPage({ locale: 'zh-CN', viewport: { width: 390, height: 844 } })
  const reports = [
    { id: 17, day: '2024-05-02', revision: 4, visibilityVersion: 8, sex: 'unknown', sources: [], metrics: [metric('5')] },
    { id: 16, day: '2024-05-01', revision: 1, sex: 'unknown', sources: [], metrics: [metric('3')] },
  ]
  reports[0].sources = [10,11].map(id => ({id,fileId:4,name:'模拟原件.pdf',mimeType:'application/pdf'}))
  reports[1].sources = [{id:12,fileId:5,name:'上次原件.pdf',mimeType:'application/pdf'}]
  Object.assign(reports[0].metrics[0],{sourceId:11,sourcePage:4})
  Object.assign(reports[1].metrics[0],{sourceId:12,sourcePage:2})
  let reorderRows = false
  const sourceReads = []
  const row = { section: '模拟检查', name: '模拟指标', current: reports[0].metrics[0], previous: reports[1].metrics[0], delta: '+2', note: '升高' }
  const history = [{ id: 71, title: '模拟分析标题', createdAt: 1700000000, scope: 'metric', provider: 'GPT', throughDay: reports[0].day }]
  const requests = [], errors = []
  page.on('pageerror', error => errors.push(error.message))
  try {
    await page.route('**/api/**', async route => {
      const req = route.request(), url = new URL(req.url())
      const path = url.pathname
      const key = req.method() + ' ' + path
      requests.push({ key, id:url.searchParams.get('id'), token: req.headers().authorization, body: req.postData() })
      if (key === 'GET /api/report/source') {
        assert.equal(req.headers().authorization,'Bearer synthetic-local-session')
        sourceReads.push([url.searchParams.get('id'),url.searchParams.get('page')])
        return route.fulfill({contentType:'application/pdf',body:'%PDF-1.4 fixture'})
      }
      if (key === 'DELETE /api/analysis/history') {
        assert.equal(url.searchParams.get('id'), '71')
        assert.equal(history.length, 1)
        history.pop()
        return route.fulfill({ json:{ deleted:true } })
      }
      const fixtures = {
        'POST /api/auth/token': { token: 'synthetic-local-session' },
        'GET /api/archive': { member: '演示账号', admin: false, providers: ['GPT'], documentProviders: ['GPT'], reports },
        'GET /api/report': { day: reports[0].day, previousDay: reports[1].day, rows: reorderRows ? [{ ...row, current: { ...row.current, code: 'other' } }, row] : [row] },
        'GET /api/import/pending': { sources: [] },
        'GET /api/analysis/history': { entries: history, total: history.length, hasMore: false },
        'GET /api/analysis/detail': { summary: {71:'模拟记录的完整正文',72:'旧趋势内容',73:'旧摘要内容'}[url.searchParams.get('id')] },
        'POST /api/trend/history': { cached:true, historyId:72 },
        'POST /api/summary/history': { cached:true, historyId:73 },
        'POST /api/trend': { summary:'模拟趋势返回结果',historyId:74,cached:false },
        'POST /api/summary': { summary:'新摘要内容',historyId:75,cached:false },
        'PUT /api/reports': { saved: true },
      }
      await route.fulfill(Object.hasOwn(fixtures, key) ? { json: fixtures[key] } : { status: 404, body: '模拟接口缺失' })
    })
    const click = label => page.getByText(label, { exact: true }).last().click()
    await page.goto(origin)
    await click('进入体检档案')
    await page.locator('input[type=password]').waitFor()
    await page.goto(origin + '/#/pages/login/index?expired=1')
    await page.getByText('登录已过期，请重新登录。', {exact:true}).waitFor()
    for (const width of [320, 390]) {
      await page.setViewportSize({width, height:844})
      assert.ok(await page.locator('.auth-panel').evaluate(panel => {
        const card = panel.getBoundingClientRect()
        const fields = Array.from(panel.querySelectorAll('.auth-title, input, uni-button, .auth-error'), item => item.getBoundingClientRect())
        return card.width > 240 && card.right <= innerWidth && fields.length >= 6 && fields.every(field =>
          field.left >= card.left && field.right <= card.right && field.top > card.top && field.bottom < card.bottom)
      }), '登录卡片应包住所有输入框和操作按钮')
    }
    await page.locator('input:not([type=password])').first().fill('演示账号')
    await page.locator('input[type=password]').fill('fixture-password')
    await click('登录')
    const actions = page.locator('.report-files .source-action')
    await actions.first().waitFor()
    async function tapEdge(button) {
      await button.scrollIntoViewIfNeeded()
      const box = await button.boundingBox()
      const panel = await page.locator('.report-files').boundingBox()
      assert.ok(box.height >= 48 && box.width >= panel.width - 2)
      await button.click({position:{x:box.width - 8,y:box.height / 2}})
    }
    await tapEdge(actions.first())
    await page.getByText('模拟原件.pdf · 查看原件',{exact:true}).waitFor()
    const fullFile = page.waitForResponse(r => new URL(r.url()).pathname === '/api/report/source')
    await tapEdge(actions.nth(1))
    await fullFile
    for (const label of ['查看本次第 4 页','查看上次第 2 页']) {
      const response = page.waitForResponse(r => new URL(r.url()).pathname === '/api/report/source')
      await click(label)
      await response
    }
    assert.deepEqual(sourceReads,[['10',null],['11','4'],['12','2']])
    await click('查看历史摘要')
    await page.getByText('旧摘要内容',{exact:true}).waitFor()
    assert.equal(requests.filter(r => r.key === 'POST /api/summary').length,0)
    await click('重新生成摘要'); await click('取消')
    assert.equal(requests.filter(r => r.key === 'POST /api/summary').length,0)
    await click('重新生成摘要'); await click('同意发送')
    await page.getByText('新摘要内容',{exact:true}).waitFor()
    assert.deepEqual(JSON.parse(requests.find(r => r.key === 'POST /api/summary').body),{provider:'GPT',consent:true,regenerate:true})
    reorderRows = true
    await click('历史趋势')
    await page.getByText('模拟指标的历史趋势', { exact: true }).waitFor()
    reorderRows = false
    assert.ok(await page.locator('.chart .segment').count() > 0)
    assert.equal(requests.filter(r => r.key === 'POST /api/trend').length, 0)
    await click('查看上次分析')
    await page.getByText('旧趋势内容',{exact:true}).waitFor()
    assert.equal(requests.filter(r => r.key === 'POST /api/trend').length, 0)
    await page.locator('uni-checkbox').last().click()
    await click('重新分析')
    await page.getByText('模拟趋势返回结果').waitFor()
    const analysis = JSON.parse(requests.find(r => r.key === 'POST /api/trend').body)
    assert.deepEqual(analysis, { code: '模拟/指标%', throughDay: reports[0].day, provider: 'GPT', consent: true, scope: 'metric', regenerate:true })
    await click('← 返回报告')
    await page.getByText(/查看历史记录.*1/).last().click()
    await page.getByText('模拟分析标题', { exact: true }).waitFor()
    assert.equal(requests.filter(r => r.key === 'GET /api/analysis/detail' && r.id === '71').length, 0)
    await page.locator('.history-item').filter({ hasText: '模拟分析标题' }).click()
    await page.getByText('模拟记录的完整正文', { exact: true }).waitFor()
    await click('删除这条记录')
    const modal = page.locator('uni-modal')
    await modal.getByText(/确定删除「模拟分析标题」/).waitFor()
    await modal.getByText('取消', {exact:true}).click()
    await page.getByText('模拟记录的完整正文', {exact:true}).waitFor()
    assert.equal(requests.filter(record => record.key === 'DELETE /api/analysis/history').length, 0)
    await click('删除这条记录')
    await modal.getByText('删除', {exact:true}).click()
    await page.getByText('暂无分析记录。', {exact:true}).waitFor()
    await click('← 返回档案')
    await page.getByText('查看历史记录', {exact:true}).last().waitFor()
    assert.deepEqual(requests.filter(record => record.key === 'DELETE /api/analysis/history').map(record => record.id), ['71'])
    await page.goto(origin + '/mobile/#/pages/archive/index')
    await click('编辑报告')
    await page.locator('.metric-block .field').filter({ hasText: '原始结果' }).locator('input').first().fill('6')
    await click('保存报告')
    await page.getByText('报告已保存。', { exact: true }).waitFor()
    const edit = JSON.parse(requests.find(r => r.key === 'PUT /api/reports').body)
    assert.equal(edit.metrics[0].value, '6')
    assert.equal(edit.visibilityVersion, 8)
    await click('完整档案工具')
    await page.waitForURL('**/desktop.html')
    await page.locator('details.account-menu summary').waitFor()
    assert.equal(requests.filter(r => r.key === 'POST /api/auth/token').length, 1)
    assert.ok(requests.filter(r => r.key === 'GET /api/archive').every(r => r.token === 'Bearer synthetic-local-session'))
    assert.deepEqual(errors, [])
  } finally {
    await browser.close()
    await server.close()
  }
})
