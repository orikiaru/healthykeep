const assert = require('node:assert/strict')
const { readFileSync } = require('node:fs')
const { join } = require('node:path')
const { test } = require('node:test')
const { createDecipheriv } = require('node:crypto')
const { runInNewContext } = require('node:vm')

const project = join(__dirname, '..')
const read = name => readFileSync(join(project, name), 'utf8')
const config = JSON.parse(read('project.config.example.json'))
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
  assert.doesNotMatch(login.match(/<form\b[^>]*>/)[0], /wx:(?:if|elif|else)/)
  assert.doesNotMatch(login, /正在检查登录状态/)
  const panelStyle = generated('app.wxss').match(/\.auth-panel\s*\{([^}]+)\}/)[1]
  assert.match(panelStyle, /(?:^|;)\s*display\s*:\s*block\b/)
  assert.match(panelStyle, /(?:^|;)\s*width\s*:\s*100%/)
  assert.match(generated('pages/archive/index.wxml'), /手动录入/)
  assert.doesNotMatch(generated('pages/archive/index.wxml'), /完整档案工具/)
  assert.equal(config.appid, 'touristappid')
  assert.equal(config.setting.urlCheck, true)
})

test('微信没有返回存储回调时可手动登录，迟到的旧令牌不会覆盖新会话', {timeout:6000}, async () => {
  function load(name, dependencies) {
    const exports = {}
    runInNewContext(generated('services/' + name + '.js'), { exports, setTimeout, clearTimeout,
      require(path) { assert.ok(Object.hasOwn(dependencies, path), path); return dependencies[path] },
    })
    return exports
  }
  const reads = [], requests = []
  const wx = {
    canIUse: () => true,
    getDeviceInfo: () => ({platform:'devtools'}),
    getAccountInfoSync: () => ({miniProgram:{envVersion:'develop'}}),
    getStorage(options) { reads.push(options) },
    setStorage(options) { assert.equal(options.encrypt, true); options.success({}) },
  }
  const vendor = { wx$1: wx, index: { request(options) {
    requests.push(options)
    options.success({ statusCode:200, data:{} })
  } } }
  const dependencies = { '../common/vendor.js':vendor, './origin.js':load('origin', {}) }
  const credentials = load('credentials', dependencies)
  const modules = {...dependencies, './credentials.js':credentials, './report-files-types.js':load('report-files-types', dependencies)}
  const session = load('session', modules)
  const timeoutRead = credentials.readToken()
  const restoring = session.restoreSession()
  assert.equal(reads.length, 2)
  assert.ok(reads.every(options => options.encrypt && options.key === 'loginSession'))
  const login = session.request('/api/auth/token', {username:'fixture',password:'fixture-password'})
  assert.equal(requests.length, 1, '手动登录立即发出请求')
  assert.equal(requests[0].header.Authorization, undefined)
  await login
  await session.setSession('new-fixture')
  reads[1].success({data:'old-fixture'})
  assert.equal(await restoring, true)
  await session.request('/api/archive')
  assert.equal(requests[1].header.Authorization, 'Bearer new-fixture')
  assert.equal(await timeoutRead, '')
  reads[0].success({data:'too-late'})
  const saved = session.restoreSession()
  assert.equal(await saved, true)
  const reload = load('session', modules)
  const autoLogin = reload.restoreSession()
  reads[2].success({data:'saved-fixture'})
  assert.equal(await autoLogin, true)
  await reload.request('/api/archive')
  assert.equal(requests[2].header.Authorization, 'Bearer saved-fixture')
  vendor.index.request = options => {
    requests.push(options)
    options.fail({errMsg:'request:fail timeout'})
  }
  await assert.rejects(reload.request('/api/archive'), /连接超时.*重试/)
  assert.equal(requests.at(-1).url, 'https://127.0.0.1:28453/api/archive')
  assert.equal(requests.at(-1).timeout, 12000)
  await assert.rejects(reload.request('/api/trend', {consent:true}), /连接超时/)
  assert.ok(requests.at(-1).timeout > 12000)
})

test('仅开发版模拟器自动使用本机 WSL，手机需要显式 HTTPS 服务', async () => {
  const { deviceOrigin, isBasicRequest, basicRequestTimeout } = await import('../../client/src/services/origin.mjs')
  for (const platform of ['devtools', 'android', 'ios']) {
    for (const version of ['develop', 'trial', 'release']) {
      assert.equal(deviceOrigin('https://QA.example.test:8443/', platform, version), 'https://qa.example.test:8443')
      assert.throws(() => deviceOrigin('http://example.test', platform, version), /HTTPS/)
      if (platform === 'devtools' && version === 'develop') {
        assert.equal(deviceOrigin('', platform, version), 'https://127.0.0.1:28453')
      } else {
        assert.throws(() => deviceOrigin('', platform, version), /HTTPS/)
        assert.throws(() => deviceOrigin('http://example.test', platform, version), /HTTPS/)
        assert.equal(deviceOrigin('https://example.test/', platform, version), 'https://example.test')
      }
    }
  }
  assert.ok(isBasicRequest('/api/auth/token') && isBasicRequest('/api/archive'))
  assert.ok(isBasicRequest('/api/trend/history') && !isBasicRequest('/api/trend') && !isBasicRequest('/api/import/draft'))
  assert.ok(basicRequestTimeout > 0 && basicRequestTimeout <= 15000)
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
