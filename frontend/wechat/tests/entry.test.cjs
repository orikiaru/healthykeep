const assert = require('node:assert/strict')
const { readFileSync } = require('node:fs')
const { join } = require('node:path')
const { test } = require('node:test')
const { createDecipheriv } = require('node:crypto')

const project = join(__dirname, '..')
const read = name => readFileSync(join(project, name), 'utf8')
const config = JSON.parse(read('project.config.json'))
const generated = name => read(join(config.miniprogramRoot, name))

test('微信工具打开编译产物，首页唯一按钮进入共享登录页', () => {
  const { pages } = JSON.parse(generated('app.json'))
  const source = JSON.parse(read('../client/src/pages.json'))
  assert.deepEqual(pages, source.pages.map(page => page.path))
  assert.equal(pages[0], 'pages/home/index')
  const links = [...generated(pages[0] + '.wxml').matchAll(/<navigator\b[^>]*>/g)]
  assert.equal(links.length, 1)
  assert.match(links[0][0], /url="\/pages\/login\/index"/)
  assert.doesNotMatch(links[0][0], /open-type="(?!navigate")/)
  for (const page of pages) {
    assert.ok(generated(page + '.js').length && generated(page + '.wxml').length)
  }
  const login = generated('pages/login/index.wxml')
  assert.match(login, /<view\b[^>]*class="[^"]*\bauth-panel\b[^"]*"[^>]*>[\s\S]*?<form\b[\s\S]*?password[\s\S]*?<\/form><\/view>/)
  assert.doesNotMatch(login, /<form\b[^>]*class="[^"]*\bauth-panel\b/)
  assert.match(generated('pages/archive/index.wxml'), /手动录入/)
  assert.doesNotMatch(generated('pages/archive/index.wxml'), /完整档案工具/)
  assert.equal(config.setting.urlCheck, true)
})

test('仅开发版模拟器自动使用本机 WSL，手机需要显式 HTTPS 服务', async () => {
  const { deviceOrigin } = await import('../../client/src/services/origin.mjs')
  for (const platform of ['devtools', 'android', 'ios']) {
    for (const version of ['develop', 'trial', 'release']) {
      if (platform === 'devtools' && version === 'develop') {
        assert.equal(deviceOrigin('', platform, version), 'https://127.0.0.1:28453')
      } else {
        assert.throws(() => deviceOrigin('', platform, version), /HTTPS/)
        assert.throws(() => deviceOrigin('http://example.test', platform, version), /HTTPS/)
        assert.equal(deviceOrigin('https://example.test/', platform, version), 'https://example.test')
      }
    }
  }
})

test('个人密钥信封可用标准 AES-GCM 解密，切换提供商后认证失败', async () => {
  const { sealProviderKey } = await import('../../client/src/services/key-envelope.mjs')
  const key = Buffer.alloc(32, 19), nonce = Buffer.alloc(12, 87)
  const sample = '仅供测试-fixture-🔐'
  const envelope = Buffer.from(sealProviderKey(key.toString('hex'), 'GPT', sample, nonce), 'hex')
  function open(provider) {
    const cipher = createDecipheriv('aes-256-gcm', key, envelope.subarray(0, 12))
    cipher.setAAD(Buffer.from(provider))
    cipher.setAuthTag(envelope.subarray(12, 28))
    return Buffer.concat([cipher.update(envelope.subarray(28)), cipher.final()]).toString()
  }
  assert.equal(open('GPT'), sample)
  assert.throws(() => open('DeepSeek'))
})
