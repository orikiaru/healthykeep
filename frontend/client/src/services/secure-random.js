const unavailable = () => Error('设备未提供安全随机数，无法保存个人密钥。')

export function secureOrigin() {
  // #ifdef H5
  return location.protocol === 'https:'
  // #endif
  return true
}

export async function createNonce() {
  if (typeof globalThis.crypto?.getRandomValues === 'function') return globalThis.crypto.getRandomValues(new Uint8Array(12))
  // #ifdef MP-WEIXIN
  if (typeof wx.getRandomValues === 'function') {
    const result = await new Promise((resolve, reject) => wx.getRandomValues({ length: 12, success: resolve, fail: () => reject(unavailable()) }))
    return new Uint8Array(result.randomValues)
  }
  // #endif
  // #ifdef APP-PLUS
  let uuid
  if (plus.os.name === 'Android') {
    const UUID = plus.android.importClass('java.util.UUID')
    uuid = String(UUID.randomUUID().toString())
  } else if (plus.os.name === 'iOS') {
    const identifier = plus.ios.invoke('NSUUID', 'UUID')
    uuid = String(plus.ios.invoke(identifier, 'UUIDString'))
    plus.ios.deleteObject(identifier)
  }
  const raw = uuid?.replace(/-/g, '')
  if (raw && /^[0-9a-f]{12}4[0-9a-f]{3}[89ab][0-9a-f]{15}$/i.test(raw)) {
    // Drop both UUID bytes containing fixed version / variant bits.
    const randomHex = raw.slice(0, 12) + raw.slice(18, 30)
    return Uint8Array.from(randomHex.match(/../g), byte => parseInt(byte, 16))
  }
  // #endif
  throw unavailable()
}
