const assert = require('node:assert/strict')
const { readFileSync } = require('node:fs')
const { join } = require('node:path')
const { test } = require('node:test')
const { runInNewContext } = require('node:vm')

const root = join(__dirname, '../miniapp')
const read = file => readFileSync(join(root, file), 'utf8')

test('首页的唯一入口打开已登记的原生档案页并保留返回栈', () => {
  const { pages } = JSON.parse(read('app.json'))
  assert.equal(pages[0], 'pages/home/index')
  const home = read(pages[0] + '.wxml')
  const links = [...home.matchAll(/<navigator\b([^>]*)>/g)]
  assert.equal(links.length, 1)
  assert.match(links[0][1], /url="\/pages\/archive\/index"/)
  assert.doesNotMatch(links[0][1], /open-type="(?!navigate")/)
  assert.ok(pages.includes('pages/archive/index'))
  for (const page of pages) {
    JSON.parse(read(page + '.json'))
    assert.ok(read(page + '.js').length && read(page + '.wxml').length)
  }
})

test('本地预览地址仅用于开发版模拟器', () => {
  function address(platform, envVersion) {
    const context = { module: { exports: {} }, wx: {
      getDeviceInfo: () => ({ platform }),
      getAccountInfoSync: () => ({ miniProgram: { envVersion } })
    } }
    runInNewContext(read('config.js'), context)
    return context.module.exports.apiOrigin()
  }
  assert.equal(address('devtools', 'develop'), 'https://127.0.0.1:28453')
  for (const platform of ['ios', 'android', 'devtools']) {
    for (const version of ['develop', 'trial', 'release']) {
      if (platform === 'devtools' && version === 'develop') continue
      const origin = address(platform, version)
      assert.ok(!origin || (new URL(origin).protocol === 'https:' && !['localhost', '127.0.0.1', '[::1]'].includes(new URL(origin).hostname)))
    }
  }
})
