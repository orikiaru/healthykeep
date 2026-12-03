import assert from 'node:assert/strict'
import { createRequire } from 'node:module'
import { after, before, describe, it } from 'node:test'
import { fileURLToPath } from 'node:url'
import { preview } from 'vite'

const require = createRequire(import.meta.url)
describe('共享页面的指标标准库', () => {
  let server, browser, origin
  before(async () => {
    const standalone = process.env.HK_STANDARDS_H5_DIR
    server = await preview({
      root: fileURLToPath(new URL('../', import.meta.url)), configFile: false, logLevel: 'error',
      ...(standalone ? { base: '/mobile/', build: { outDir: standalone } } : {}),
      preview: { host: '127.0.0.1', port: 0 },
    })
    origin = 'http://127.0.0.1:' + server.httpServer.address().port
    browser = await require('playwright').chromium.launch({ channel: process.env.HK_BROWSER_CHANNEL || undefined })
  })
  after(async () => { await browser?.close(); await server?.close() })

  async function open(page, admin) {
    const errors = [], writes = [], suggestions = [], filters = []
    page.on('pageerror', error => errors.push(error.message))
    const standards = [
      { code: 'fpg', group: '合成分组', name: '空腹血糖', keywords: [], units: ['mmol/L'], policy: 'numeric', sexScope: 'all' },
      { code: 'fixture-male', group: '合成分组', name: '测试男性项目', keywords: [], units: ['U'], policy: 'numeric', sexScope: 'male' },
      { code: 'fixture-female', group: '合成分组', name: '测试女性项目', keywords: [], units: ['U'], policy: 'numeric', sexScope: 'female' },
      { code: 'fixture-private', group: '合成私密分组', name: '模拟隐私项目', keywords: ['合成隐私别名'], units: ['U'], policy: 'numeric', sexScope: 'all', isPrivate:true },
    ]
    const reports = [{ id: 1, day: '2024-01-02', sex: 'female', metrics: [{ name: '空腹血葡萄糖', code: 'raw/synthetic', unit: 'mmol/L', value: '4' }] }]
    await page.route('**/api/**', async route => {
      const req = route.request(), url = new URL(req.url())
      const key = req.method() + ' ' + url.pathname
      if (key === 'GET /api/standards') {
        const sex = url.searchParams.get('sex')
        filters.push(sex)
        return route.fulfill({ json: { standards: standards.filter(item => !sex || [sex, 'all'].includes(item.sexScope)) } })
      }
      if (key === 'POST /api/standards/suggest') {
        suggestions.push(req.postDataJSON())
        return route.fulfill(admin ? { json: { code: 'fpg', name: '空腹血糖', keyword: '合成别名', sexScope: 'all' } } : { status: 403, body: '仅管理员可操作' })
      }
      if (key === 'POST /api/admin/standards') {
        const body = req.postDataJSON()
        writes.push(body)
        if (!admin) return route.fulfill({ status: 403, body: '仅管理员可操作' })
        standards[0].keywords.push(...body.keywords)
        return route.fulfill({ json: { standards } })
      }
      const fixtures = {
        'POST /api/auth/token': { token: 'synthetic-standard-token', admin },
        'GET /api/archive': { member: '模拟账号', admin, providers: ['GPT'], documentProviders: [], reports },
        'GET /api/report': { day: reports[0].day, rows: [] },
        'GET /api/analysis/history': { entries: [], total: 0 },
        'GET /api/import/pending': { sources: [] },
      }
      return route.fulfill(Object.hasOwn(fixtures, key) ? { json: fixtures[key] } : { status: 404, body: '缺少虚构接口' })
    })
    const click = label => page.getByText(label, { exact: true }).last().click()
    await page.goto(origin + '/mobile/')
    await click('进入体检档案')
    await page.locator('input:not([type=password])').first().fill('模拟账号')
    await page.locator('input[type=password]').fill('fixture-password')
    await click('登录')
    await click('指标标准库')
    await page.getByText('测试女性项目', { exact: true }).waitFor()
    return { errors, writes, suggestions, filters, click }
  }
  it('普通成员按报告性别浏览，只能查阅', async () => {
    const page = await browser.newPage({ viewport: { width: 390, height: 844 } })
    try {
      const { errors, writes, suggestions, filters } = await open(page, false)
      assert.deepEqual(filters, ['female'])
      const privacyButton = label => page.getByText(label, {exact:true}).last()
      assert.equal(await page.getByText('模拟隐私项目', {exact:true}).count(), 0)
      await privacyButton('展开隐私标签').click()
      await page.getByText('模拟隐私项目', {exact:true}).waitFor()
      await page.getByText(/关键词.*合成隐私别名/).waitFor()
      await privacyButton('收起隐私标签').click()
      assert.equal(await page.getByText('模拟隐私项目', {exact:true}).count(), 0)
      for (const text of ['测试男性项目', '维护项目', '新建标准项目', '批量归类', 'AI 推荐标签']) {
        assert.equal(await page.getByText(text, { exact: true }).count(), 0)
      }
      await page.locator('.field').filter({ hasText: '搜索标准库' }).locator('input').fill('血糖')
      await page.getByText('测试女性项目', { exact: true }).waitFor({ state: 'hidden' })
      await page.goto(origin + '/mobile/#/pages/standards/index?sex=unknown')
      await page.reload()
      await page.getByText('空腹血糖', { exact: true }).waitFor()
      assert.equal(filters.at(-1), 'unknown')
      assert.equal(await page.getByText('测试女性项目', { exact: true }).count(), 0)
      assert.deepEqual(writes, [])
      assert.deepEqual(suggestions, [])
      assert.deepEqual(errors, [])
    } finally { await page.close() }
  })
  it('管理员确认 AI 候选后保存，批量保存只提交已勾选的建议', async () => {
    const page = await browser.newPage({ viewport: { width: 390, height: 844 } })
    try {
      const { errors, writes, suggestions, filters, click } = await open(page, true)
      assert.deepEqual(filters, [null])
      await page.getByText('测试男性项目', { exact: true }).waitFor()
      await click('归类检查关键词')
      await page.locator('.field').filter({ hasText: '原始检查名称或关键词' }).locator('input').fill('合成别名')
      await page.locator('.field').filter({ hasText: '报告单位' }).locator('input').fill('mmol/L')
      assert.deepEqual(suggestions, [])
      await page.locator('uni-checkbox').first().click()
      await click('AI 推荐标签')
      await page.getByText('推荐已有项目', { exact: true }).waitFor()
      assert.deepEqual(suggestions, [{ name: '合成别名', unit: 'mmol/L', sex: 'female', provider: 'GPT', consent: true }])
      await click('采用推荐')
      assert.deepEqual(writes, [])
      await click('确认保存到标准库')
      await page.getByText(/已保存到全体成员共用/).waitFor()
      assert.deepEqual(writes, [{ code: 'fpg', keywords: ['合成别名'], removeKeywords: [] }])
      await click('批量归类')
      await click('选择全部可采用建议')
      await click('确认保存所选项目（1）')
      await page.getByText(/已保存 1 项，失败 0 项/).waitFor()
      assert.deepEqual(writes[1], { code: 'fpg', keywords: ['空腹血葡萄糖'], removeKeywords: [] })
      assert.equal(suggestions.length, 1)
      assert.deepEqual(errors, [])
    } finally { await page.close() }
  })
})
