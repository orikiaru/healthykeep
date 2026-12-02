export function deviceOrigin(httpsOrigin, platform, environment) {
  if (httpsOrigin) {
    const match = /^https:\/\/([a-z0-9.-]+|\[[a-f0-9:]+\])(?::([0-9]{1,5}))?\/?$/i.exec(httpsOrigin)
    if (!match || (match[2] && (Number(match[2]) < 1 || Number(match[2]) > 65535))) {
      throw Error('接口地址须为 HTTPS 域名，可带端口。请在构建时通过 --api-base-url 指定。')
    }
    const port = Number(match[2])
    return 'https://' + match[1].toLowerCase() + (port && port !== 443 ? ':' + port : '')
  }
  if (platform === 'devtools' && environment === 'develop') return 'https://127.0.0.1:28453'
  throw Error('当前安装包缺少服务地址，请使用 --api-base-url 指定手机可访问的 HTTPS 域名后重新构建。')
}

export function isBasicRequest(path) {
  return /^\/api\/(?:auth\/(?:token|register)|archive|report|analysis\/(?:history|detail)|(?:summary|trend)\/history)(?:\?|$)/.test(path)
}

export const basicRequestTimeout = 12000

export function apiStorageKey(name) {
  const configured = import.meta.env?.VITE_API_BASE_URL
  return configured ? name + '@' + deviceOrigin(configured) : name
}
