import { copyFileSync, constants } from 'node:fs'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { deviceOrigin } from './client/src/services/origin.mjs'

const [target, ...args] = process.argv.slice(2)
const buildArgs = []
let configured = process.env.VITE_API_BASE_URL
for (let index = 0; index < args.length; index++) {
  if (args[index] === '--api-base-url') configured = args[++index] || ''
  else if (args[index].startsWith('--api-base-url=')) configured = args[index].slice('--api-base-url='.length)
  else { buildArgs.push(args[index]); continue }
  if (!configured) throw Error('--api-base-url 需要填入 HTTPS 域名。')
}
const env = { ...process.env }
if (configured !== undefined) {
  env.VITE_API_BASE_URL = configured ? deviceOrigin(configured) : ''
}

function run(project, script, args = []) {
  const cwd = fileURLToPath(new URL('./' + project + '/', import.meta.url))
  const result = spawnSync(process.execPath, [script, ...args], { cwd, env, stdio: 'inherit' })
  if (result.error) throw result.error
  if (result.status !== 0) process.exit(result.status || 1)
}

if (!['web', 'h5', 'mp-weixin', 'app'].includes(target)) throw Error('请选择 web、h5、mp-weixin 或 app。')
if (target === 'mp-weixin') {
  const template = new URL('./wechat/project.config.example.json', import.meta.url)
  const local = new URL('./wechat/project.config.json', import.meta.url)
  try {
    copyFileSync(template, local, constants.COPYFILE_EXCL)
  } catch (error) {
    if (error.code !== 'EEXIST') throw error
  }
}
const platform = target === 'web' ? 'h5' : target
const customOutput = buildArgs.some(arg => arg === '--outDir' || arg.startsWith('--outDir='))
const output = platform === 'mp-weixin' && !customOutput ? ['--outDir', '../wechat/miniapp/generated'] : []
run('client', 'node_modules/@dcloudio/vite-plugin-uni/bin/uni.js', ['build', '-p', platform, ...output, ...(target === 'web' ? [] : buildArgs)])
if (target === 'web') {
  run('web', 'scripts/stage-mobile.mjs')
  run('web', 'scripts/prepare-reader.cjs')
  run('web', 'node_modules/vite/bin/vite.js', ['build', ...buildArgs])
}
