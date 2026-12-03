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

test('照片和 PDF 可混选、追加及移除，原件与草稿逐份保留，识别遵循并发上限', async () => {
  const server = await preview({ root: fileURLToPath(new URL('../', import.meta.url)), configFile: false, logLevel: 'error',
    preview: { host: '127.0.0.1', port: 0 }, plugins:[{
      name:'fixture-recognition-stream',
      configurePreviewServer(server) { server.middlewares.use('/api/import/draft', handleRecognition) },
    }] })
  const browser = await createRequire(import.meta.url)('playwright').chromium.launch({ channel: process.env.HK_BROWSER_CHANNEL || undefined })
  const page = await browser.newPage()
  const files = new Map(), sources = new Map(), inputs = new Map(), drafts = new Map(), saves = []
  let active = 0, peak = 0
  let release
  const overlap = new Promise(resolve => { release = resolve })
  async function handleRecognition(req, res) {
    const url = new URL(req.url, 'http://localhost')
    const id = Number(url.searchParams.get('id')), source = sources.get(id)
    const chunks = []
    for await (const chunk of req) chunks.push(chunk)
    inputs.set(id, {bytes:Buffer.concat(chunks), type:req.headers['content-type'], consent:url.searchParams.get('consent')})
    active++; peak = Math.max(peak, active)
    res.writeHead(200, {'Content-Type':'text/event-stream'})
    const progress = {round:source.name === 'scan.png' ? 3 : 2,parallel:source.name !== 'scan.png',phase:'output',chunks:3}
    res.write('event: progress\ndata: ' + JSON.stringify(progress) + '\n\n')
    await overlap
    active--
    const sourcePage = source.type === 'application/pdf' ? 2 : 1
    const result = {day:'2024-04-02', sex:'unknown', attempts:2, metrics:[{name:'虚构指标', value:'11', unit:'U', sourcePage}]}
    drafts.set(id,result)
    res.end('event: result\ndata: ' + JSON.stringify(result) + '\n\n')
  }
  try {
    const large = await sampleReport(page, true), small = await sampleReport(page, false)
    assert.ok(large.length > 200 * 1024)
    const photo = Buffer.from(await page.evaluate(() => {
      const canvas = document.createElement('canvas')
      canvas.width = canvas.height = 480
      const ctx = canvas.getContext('2d'), pixels = ctx.createImageData(480,480)
      let seed = 51
      for (let i = 0; i < pixels.data.length; i += 4) {
        seed = (1664525 * seed + 1013904223) >>> 0
        pixels.data.set([seed >>> 24, (seed >>> 16) & 255, (seed >>> 8) & 255, 255], i)
      }
      ctx.putImageData(pixels, 0, 0)
      return canvas.toDataURL('image/png').split(',')[1]
    }), 'base64')
    assert.ok(photo.length > 102400)
    files.set('large.pdf', large); files.set('small.pdf', small)
    files.set('scan.png', photo); files.set('CT.png', photo)
    await page.route('**/api/**', async route => {
      const req = route.request(), url = new URL(req.url()), path = url.pathname
      if (path === '/api/report/source/match') return route.fulfill({json:{sourceId:0}})
      const json = value => route.fulfill({ json: value })
      if (path === '/api/auth/token') return json({ token: 'local-synthetic-import' })
      if (path === '/api/archive') return json({ member: '虚构成员', admin: false, reports: [], providers: ['GPT'], documentProviders: ['GPT'], importConcurrency: 2 })
      if (path === '/api/account/model-key') return json({ configured: false })
      if (path === '/api/analysis/history') return json({ total: 0, hasMore: false, entries: [] })
      if (path === '/api/reports/preview') {
        const [row] = req.postDataJSON().metrics
        assert.ok(sources.has(row.sourceId))
        return json({added:0,updated:0,ignored:0,conflicts:[{
          name:row.name,reason:'合成值有分歧',incoming:row,saved:{value:'17',unit:'',reference:'',sourcePage:1},
        }]})
      }
      if (path === '/api/import/pending') {
        if (req.method() === 'DELETE') { for (const id of req.postDataJSON().sourceIds) drafts.delete(id); return json({deleted:true}) }
        if (url.searchParams.has('id')) return json(drafts.get(Number(url.searchParams.get('id'))))
        return json({ sources: Array.from(drafts.keys(), id => ({id, name:sources.get(id).name, mimeType:sources.get(id).type})) })
      }
      if (path === '/api/report/source' && req.method() === 'POST') {
        const id = sources.size + 1
        sources.set(id, { name: url.searchParams.get('name'), type: req.headers()['content-type'], bytes: req.postDataBuffer() })
        return json({ sourceId: id, hasThumbnail: true })
      }
      if (path === '/api/report/source' && req.method() === 'PUT') {
        const source = sources.get(Number(url.searchParams.get('id')))
        source.pages ||= []
        source.pages.push({number:Number(url.searchParams.get('page')), bytes:req.postDataBuffer()})
        return json({saved:true})
      }
      if (path === '/api/import/draft') return route.continue()
      if (path === '/api/reports' && req.method() === 'POST') {
        const body = req.postDataJSON(); saves.push(body)
        for (const id of body.confirmDraftIds || []) drafts.delete(id)
        return json({added:1})
      }
      return route.fulfill({ status: 404, body: '虚构接口未配置' })
    })
    const click = label => page.getByText(label, { exact: true }).last().click()
    await page.goto('http://127.0.0.1:' + server.httpServer.address().port)
    await click('进入体检档案')
    await page.locator('input').first().fill('虚构成员'); await page.locator('input[type=password]').fill('fixture-password')
    await click('登录'); await click('照片 / PDF 识别录入')
    assert.equal(await page.getByText('选择照片', {exact:true}).count(),0)
    const choose = async (label, names) => {
      const choosing = page.waitForEvent('filechooser')
      await click(label)
      const chooser = await choosing
      assert.ok(chooser.isMultiple())
      await chooser.setFiles(names.map(name => ({
        name, mimeType:name.endsWith('.pdf') ? 'application/pdf' : 'image/png', buffer:files.get(name) || photo,
      })))
    }
    await choose('选择照片或 PDF',['large.pdf','scan.png','small.pdf'])
    await page.getByText('large.pdf', { exact: true }).waitFor()
    await page.getByText(/同意将所选原件/).click()
    await choose('选择照片或 PDF',['CT.png','remove-me.png'])
    await page.locator('.file-card').filter({hasText:'remove-me.png'}).getByText('移除').click()
    assert.equal(await page.locator('.file-card').count(),4)
    assert.ok(await page.getByText('开始批量识别',{exact:true}).evaluate(button => button.closest('uni-button').hasAttribute('disabled')))
    await choose('选择照片或 PDF', Array.from({length:7}, (_,index) => 'extra-' + index + '.png'))
    await page.getByText(/本批还可添加 6 份文件/).waitFor()
    assert.equal(await page.locator('.file-card').count(),4)
    assert.equal(sources.size, 0); assert.equal(inputs.size, 0)
    await page.getByText(/同意将所选原件/).click(); await click('开始批量识别')
    for (const [name,label] of [['large.pdf','前两轮并行识别'],['scan.png','第 3 轮复核']]) {
      const meter = page.locator('.file-card').filter({hasText:name}).locator('.ai-progress')
      await meter.getByText(label + ' · 模型正在输出').waitFor({timeout:12000})
      assert.ok(await meter.locator('.track').isVisible())
      await meter.getByText(/已等待 [1-9]\d* 秒/).waitFor({timeout:4000})
    }
    assert.equal(await page.locator('.file-card .ai-progress').count(),2)
    release()
    await page.waitForFunction(() => Array.from(document.querySelectorAll('.file-card')).filter(row => row.textContent.includes('识别完成')).length === 4)
    assert.equal(await page.locator('.ai-progress').count(),0)
    assert.equal(inputs.size, 4); assert.equal(peak, 2)
    assert.equal(saves.length, 0)
    for (const [id, source] of sources) {
      assert.deepEqual(source.bytes, files.get(source.name))
      if (source.type === 'application/pdf') {
        assert.deepEqual(source.pages.map(item => item.number), [1,2])
        const original = await PDFDocument.load(source.bytes)
        for (const item of source.pages) {
          const sentPage = await PDFDocument.load(item.bytes)
          assert.equal(sentPage.getPageCount(),1)
          assert.deepEqual(sentPage.getPage(0).getSize(), original.getPage(item.number - 1).getSize())
        }
      } else assert.equal(source.pages, undefined)
      const sent = inputs.get(id)
      assert.equal(sent.consent, 'true')
      if (source.name === 'scan.png') {
        assert.equal(sent.type,'image/jpeg')
        assert.ok(sent.bytes?.length && sent.bytes.length < photo.length)
        assert.equal(sent.bytes.readUInt16BE(0),0xffd8)
        continue
      }
      if (source.name === 'CT.png') assert.equal(sent.type,'image/png')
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
    await page.getByText('合成值有分歧', {exact:true}).waitFor()
    await page.getByText('已有：17 · 第 1 页', {exact:true}).waitFor()
    assert.equal(saves.length,0)
    await click('保存报告')
    await page.getByText('报告已保存。', { exact: true }).waitFor()
    assert.equal(saves.length, 1)
    const id = saves[0].metrics[0].sourceId
    assert.equal(sources.get(id).name, 'large.pdf'); assert.equal(saves[0].metrics[0].sourcePage, 2)
    assert.deepEqual(saves[0].confirmDraftIds, [id])
    await page.goto('http://127.0.0.1:' + server.httpServer.address().port + '/mobile/#/pages/import/index?mode=pending')
    await page.reload()
    await page.locator('.file-card').filter({hasText:'scan.png'}).getByText('核对表单').click()
    await page.getByText('第 1 页',{exact:true}).waitFor()
    await click('保存报告'); await page.getByText('报告已保存。',{exact:true}).waitFor()
    const photoId = saves[1].metrics[0].sourceId
    assert.equal(sources.get(photoId).name,'scan.png')
    assert.deepEqual(saves[1].confirmDraftIds,[photoId])
    await page.locator('.file-card').filter({hasText:'CT.png'}).getByText('核对表单').click()
    await click('删除这份待确认表单'); await click('删除')
    await page.getByText('已删除待确认表单。',{exact:true}).waitFor()
    assert.deepEqual(Array.from(drafts.keys(), id => sources.get(id).name),['small.pdf'])
  } finally { release(); await browser.close(); await server.close() }
})
