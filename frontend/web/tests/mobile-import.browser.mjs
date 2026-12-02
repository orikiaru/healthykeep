import assert from 'node:assert/strict'
import { createRequire } from 'node:module'
import { fileURLToPath } from 'node:url'
import { test } from 'node:test'
import { preview } from 'vite'
import { decodePDFRawStream, PDFDocument } from 'pdf-lib'

async function sampleReport(page, illustrated) {
  const doc = await PDFDocument.create()
  const sheet = doc.addPage([360, 240])
  if (illustrated) {
    const data = await page.evaluate(() => {
      const canvas = document.createElement('canvas')
      canvas.width = 1600; canvas.height = 1000
      const ctx = canvas.getContext('2d'), pixels = ctx.createImageData(canvas.width, canvas.height)
      let sample = 42
      for (let i = 0; i < pixels.data.length; i += 4) {
        sample = (1664525 * sample + 1013904223) >>> 0
        pixels.data.set([sample >>> 24, sample >>> 16 & 255, sample >>> 8 & 255, 255], i)
      }
      ctx.putImageData(pixels, 0, 0)
      return canvas.toDataURL('image/jpeg', 0.94).split(',')[1]
    })
    sheet.drawImage(await doc.embedJpg(Buffer.from(data, 'base64')), { x: 0, y: 0, width: 360, height: 240 })
  }
  sheet.drawText('Fictional report', { size: 12 })
  doc.addPage([240, 360]).drawText('Fictional small print', { size: 7 })
  return Buffer.from(await doc.save())
}

function pageTextOperators(doc, index) {
  return Buffer.concat(doc.getPage(index).node.Contents().asArray().map(ref => Buffer.from(decodePDFRawStream(doc.context.lookup(ref)).decode())))
}

test('同一录入页按服务上限并发，上传原件、压缩副本保留文字，核对后才写入报告', async () => {
  const server = await preview({ root: fileURLToPath(new URL('../', import.meta.url)), configFile: false, logLevel: 'error', preview: { host: '127.0.0.1', port: 0 } })
  const browser = await createRequire(import.meta.url)('playwright').chromium.launch({ channel: process.env.HK_BROWSER_CHANNEL || undefined })
  const page = await browser.newPage()
  const files = new Map(), sources = new Map(), inputs = new Map(), saves = []
  let active = 0, peak = 0
  let release, gateTimer
  const overlap = new Promise(resolve => { release = resolve })
  try {
    const large = await sampleReport(page, true), small = await sampleReport(page, false)
    assert.ok(large.length > 200 * 1024)
    files.set('large.pdf', large); files.set('small.pdf', small); files.set('third.pdf', small)
    await page.route('**/api/**', async route => {
      const req = route.request(), url = new URL(req.url()), path = url.pathname
      const json = value => route.fulfill({ json: value })
      if (path === '/api/auth/token') return json({ token: 'local-synthetic-import' })
      if (path === '/api/archive') return json({ member: '虚构成员', admin: false, reports: [], providers: ['GPT'], documentProviders: ['GPT'], importConcurrency: 2 })
      if (path === '/api/account/model-key') return json({ configured: false })
      if (path === '/api/analysis/history') return json({ total: 0, hasMore: false, entries: [] })
      if (path === '/api/import/pending') return json({ sources: [] })
      if (path === '/api/report/source' && req.method() === 'POST') {
        const id = sources.size + 1
        sources.set(id, { name: url.searchParams.get('name'), bytes: req.postDataBuffer() })
        return json({ sourceId: id, hasThumbnail: true })
      }
      if (path === '/api/import/draft') {
        const id = Number(url.searchParams.get('id'))
        active++; peak = Math.max(peak, active)
        inputs.set(id, { bytes: req.postDataBuffer(), consent: url.searchParams.get('consent') })
        if (active === 2) release()
        if (!gateTimer) gateTimer = setTimeout(release, 10000)
        await overlap
        active--
        return json({ day: '2024-04-02', sex: 'unknown', attempts: 2, metrics: [{ name: '虚构指标', value: '11', unit: 'U', sourcePage: 2 }] })
      }
      if (path === '/api/reports' && req.method() === 'POST') { saves.push(req.postDataJSON()); return json({ added: 1 }) }
      return route.fulfill({ status: 404, body: '虚构接口未配置' })
    })
    const click = label => page.getByText(label, { exact: true }).last().click()
    await page.goto('http://127.0.0.1:' + server.httpServer.address().port)
    await click('进入体检档案')
    await page.locator('input').first().fill('虚构成员'); await page.locator('input[type=password]').fill('fixture-password')
    await click('登录'); await click('照片 / PDF 识别录入')
    const choosing = page.waitForEvent('filechooser')
    await click('选择 PDF（可多选）')
    await (await choosing).setFiles(Array.from(files, ([name, buffer]) => ({ name, buffer, mimeType: 'application/pdf' })))
    await page.getByText('large.pdf', { exact: true }).waitFor()
    assert.equal(sources.size, 0); assert.equal(inputs.size, 0)
    await page.getByText(/同意将所选原件/).click(); await click('开始批量识别')
    await page.waitForFunction(() => Array.from(document.querySelectorAll('.file-card')).filter(row => row.textContent.includes('识别完成')).length === 3)
    assert.equal(inputs.size, 3); assert.equal(peak, 2)
    assert.equal(saves.length, 0)
    for (const [id, source] of sources) {
      assert.deepEqual(source.bytes, files.get(source.name))
      const sent = inputs.get(id)
      assert.equal(sent.consent, 'true')
      if (source.name !== 'large.pdf') { assert.equal(sent.bytes?.length || 0, 0); continue }
      assert.ok(sent.bytes?.length && sent.bytes.length < large.length)
      const [original, compressed] = await Promise.all([PDFDocument.load(large), PDFDocument.load(sent.bytes)])
      assert.equal(compressed.getPageCount(), 2)
      for (const index of [0, 1]) {
        assert.deepEqual(original.getPage(index).getSize(), compressed.getPage(index).getSize())
        assert.deepEqual(pageTextOperators(original, index), pageTextOperators(compressed, index))
      }
    }
    await page.locator('.file-card').filter({ hasText: 'large.pdf' }).getByText('核对表单').click()
    await page.getByText('第 2 页', { exact: true }).waitFor()
    await click('保存报告')
    await page.getByText('报告已保存。', { exact: true }).waitFor()
    assert.equal(saves.length, 1)
    const id = saves[0].metrics[0].sourceId
    assert.equal(sources.get(id).name, 'large.pdf'); assert.equal(saves[0].metrics[0].sourcePage, 2)
    assert.deepEqual(saves[0].confirmDraftIds, [id])
  } finally { clearTimeout(gateTimer); await browser.close(); await server.close() }
})
