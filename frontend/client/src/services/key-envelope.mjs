import { gcm } from '@noble/ciphers/aes'
import { bytesToHex, hexToBytes } from '@noble/ciphers/utils'

// encodeURIComponent supplies UTF-8 even on devices without TextEncoder.
function utf8(text) {
  const encoded = encodeURIComponent(text).replace(/%([\da-f]{2})/gi, (_, byte) => String.fromCharCode(parseInt(byte, 16)))
  return Uint8Array.from(encoded, char => char.charCodeAt(0))
}

export function sealProviderKey(uploadKey, provider, secret, nonce) {
  if (!/^[\da-f]{64}$/i.test(uploadKey) || nonce.length !== 12) throw Error('个人密钥加密参数无效。')
  const key = hexToBytes(uploadKey), bytes = utf8(secret)
  try {
    const sealed = gcm(key, nonce, utf8(provider)).encrypt(bytes)
    return bytesToHex(nonce) + bytesToHex(sealed.slice(-16)) + bytesToHex(sealed.slice(0, -16))
  } finally { key.fill(0); bytes.fill(0) }
}
