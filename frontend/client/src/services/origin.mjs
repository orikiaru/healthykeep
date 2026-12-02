export function deviceOrigin(httpsOrigin, platform, environment) {
  if (platform === 'devtools' && environment === 'develop') return 'https://127.0.0.1:28453'
  if (httpsOrigin && /^https:\/\/[a-z0-9.-]+(?::\d+)?\/?$/i.test(httpsOrigin)) return httpsOrigin.replace(/\/$/, '')
  throw Error('请先配置设备可访问的 HTTPS 档案服务。')
}
