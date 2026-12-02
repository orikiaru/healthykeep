import { downloadSource } from './session.js'
import { compressPdfBytes } from '../../../web/src/report-compression.js'
import { scannedCover } from './pdf-cover.js'
import { fileMimeType, imageTypes, maxReportBytes as maxBytes, pdfType } from './report-files-types.js'
// #ifdef APP-PLUS
import { chooseAppDocuments } from './report-files-app.js'
// #endif

const targetBytes = 100 * 1024
let serial = 0
export const review = null

function call(fn, options) {
  return new Promise((resolve, reject) => fn({ ...options, success: resolve, fail: reject }))
}

function appFile(path) {
  return new Promise((resolve, reject) => plus.io.resolveLocalFileSystemURL(path, entry => entry.file(resolve, reject), reject))
}

export async function choose(kind, remaining) {
  try {
    if (kind === 'mixed') {
      let fileSource = '从系统文件选择'
      // #ifdef MP-WEIXIN
      fileSource = '从聊天选择文件'
      // #endif
      const source = await call(uni.showActionSheet, { itemList: [fileSource, '从相册选择或拍照'] })
      if (source.tapIndex === 1) kind = 'image'
    }
    let items
    if (kind !== 'image') {
      // #ifdef MP-WEIXIN
      const options = kind === 'pdf' ? { type: 'file', extension: ['pdf'] } : { type: 'all' }
      items = (await call(wx.chooseMessageFile, { ...options, count: remaining })).tempFiles
      // #endif
      // #ifdef APP-PLUS
      items = await chooseAppDocuments(kind, remaining)
      // #endif
    } else {
      items = (await call(uni.chooseImage, { count: Math.min(remaining, 9), sizeType: ['original'], sourceType: ['album', 'camera'] })).tempFiles
    }
    return Promise.all(items.map(async item => {
      const path = item.path || item.tempFilePath
      const name = item.name || path.split('/').pop()
      let type = item.mimeType || fileMimeType(name) || fileMimeType(path)
      if (kind === 'image' || item.type === 'image' || imageTypes.includes(type)) {
        const info = await call(uni.getImageInfo, { src: path })
        if (info.type) type = fileMimeType(info.type)
        if (type === pdfType) type = ''
      }
      let size = item.size
      // #ifdef APP-PLUS
      if (!size) size = (await appFile(path)).size
      // #endif
      return { path, name, size, type }
    }))
  } catch (error) {
    if (/cancel|取消/i.test(error.errMsg || error.message || '')) return []
    throw Error(error.message || error.errMsg || '读取所选文件失败。')
  }
}

export async function bytes(file) {
  // #ifdef MP-WEIXIN
  const fs = wx.getFileSystemManager()
  const result = await call(fs.readFile.bind(fs), { filePath: file.path })
  return result.data
  // #endif
  // #ifdef APP-PLUS
  const entry = await appFile(file.path)
  if (entry.size > maxBytes) throw Error('来源原件超过 8 MiB。')
  return new Promise((resolve, reject) => {
    const reader = new plus.io.FileReader()
    reader.onload = event => {
      try { resolve(uni.base64ToArrayBuffer(event.target.result.split(',')[1])) }
      catch { reject(Error('无法读取所选文件。')) }
    }
    reader.onerror = () => reject(Error('无法读取所选文件。'))
    reader.readAsDataURL(entry)
  })
  // #endif
}

function imageType(buffer) {
  const header = new Uint8Array(buffer, 0, Math.min(12, buffer.byteLength))
  if (header[0] === 0xff && header[1] === 0xd8) return 'image/jpeg'
  if (header[0] === 0x89 && header[1] === 0x50) return 'image/png'
  if (header[0] === 0x52 && header[8] === 0x57) return 'image/webp'
  return ''
}

async function compressImage(path, edge, quality) {
  const info = await call(uni.getImageInfo, { src: path })
  const ratio = Math.min(1, edge / Math.max(info.width, info.height))
  const width = Math.max(1, Math.round(info.width * ratio))
  const height = Math.max(1, Math.round(info.height * ratio))
  const result = await call(uni.compressImage, {
    src: path, quality, compressedWidth: width, compressedHeight: height,
    width: width + 'px', height: height + 'px',
  })
  const body = await bytes({ path: result.tempFilePath })
  const encoded = await call(uni.getImageInfo, { src: result.tempFilePath })
  return { body, type: imageType(body), size: body.byteLength, width: encoded.width, height: encoded.height }
}

async function temporaryJpeg(jpeg) {
  const name = 'healthykeep-scan-' + Date.now() + '-' + (++serial) + '.jpg'
  const data = jpeg.buffer.slice(jpeg.byteOffset, jpeg.byteOffset + jpeg.byteLength)
  // #ifdef MP-WEIXIN
  const fs = wx.getFileSystemManager()
  const path = wx.env.USER_DATA_PATH + '/' + name
  await call(fs.writeFile.bind(fs), { filePath: path, data })
  return { path, remove: () => call(fs.unlink.bind(fs), { filePath: path }) }
  // #endif
  // #ifdef APP-PLUS
  const storage = await new Promise((resolve, reject) => plus.io.requestFileSystem(plus.io.PRIVATE_DOC, resolve, reject))
  const entry = await new Promise((resolve, reject) => storage.root.getFile(name, { create: true, exclusive: true }, resolve, reject))
  const remove = () => new Promise((resolve, reject) => entry.remove(resolve, reject))
  try {
    const writer = await new Promise((resolve, reject) => entry.createWriter(resolve, reject))
    await new Promise((resolve, reject) => {
      writer.onwrite = resolve
      writer.onerror = reject
      writer.writeAsBinary(uni.arrayBufferToBase64(data))
    })
    return { path: entry.toLocalURL(), remove }
  } catch (error) { await remove(); throw error }
  // #endif
}

async function compressScan({ jpeg, width, height, budget }) {
  const temp = await temporaryJpeg(jpeg)
  try {
    const info = await call(uni.getImageInfo, { src: temp.path })
    if (info.width !== width || info.height !== height || (info.orientation && info.orientation !== 'up')) return null
    let best
    for (const [edge, quality] of [[2200, 82], [1800, 68], [1440, 55]]) {
      const attempt = await compressImage(temp.path, edge, quality)
      if (attempt.type === 'image/jpeg' && (!best || attempt.size < best.size)) best = attempt
      if (best && best.size <= budget) break
    }
    return best && { bytes: new Uint8Array(best.body), width: best.width, height: best.height }
  } finally { await temp.remove() }
}

export async function prepare(file, imaging) {
  const original = { body: null, type: file.type, size: file.size }
  if (imaging || file.size <= targetBytes) return original
  if (file.type === 'application/pdf') {
    try {
      const rewritten = await compressPdfBytes(await bytes(file), compressScan)
      if (rewritten) return { body: rewritten.buffer.slice(rewritten.byteOffset, rewritten.byteOffset + rewritten.byteLength), size: rewritten.byteLength, type: file.type }
    } catch { /* Unsupported and encrypted PDFs keep their original bytes. */ }
    return original
  }
  let best = original
  for (const [edge, quality] of [[2200, 82], [1800, 68], [1440, 55]]) {
    try {
      const result = await compressImage(file.path, edge, quality)
      if (result.type && result.size < best.size) best = result
      if (best.size <= targetBytes) break
    } catch { break }
  }
  return best
}

export async function thumbnail(file) {
  let path = file.path, temp
  if (file.type === 'application/pdf') {
    const jpeg = await scannedCover(await bytes(file))
    if (!jpeg) return null
    temp = await temporaryJpeg(jpeg)
    path = temp.path
  }
  try {
    const result = await compressImage(path, 320, 65)
    return result.type === 'image/jpeg' && result.size <= targetBytes ? result.body : null
  } finally { if (temp) await temp.remove() }
}

export async function preview(source) {
  const path = source.path || await downloadSource(source.id, source.sourcePage)
  if ((source.type || source.mimeType) === 'application/pdf') {
    await call(uni.openDocument, { filePath: path, fileType: 'pdf', showMenu: false })
  } else {
    await call(uni.previewImage, { current: path, urls: [path] })
  }
}
