import { uploadReportSource } from './source-upload.js'
import { request } from './session.js'
import { sourceReadPath, acceptsReport, maxReportBytes, maxReportFiles } from './report-files-types.js'
export { maxReportFiles } from './report-files-types.js'
// #ifdef H5
import * as files from './report-files-web.js'
// #endif
// #ifndef H5
import * as files from './report-files-device.js'
// #endif

export const supportsTextReview = typeof files.review === 'function'
export const readReportText = (file, progress = () => {}) => files.review(file, progress)

export async function chooseReportFiles(kind, remaining = maxReportFiles) {
  if (!Number.isInteger(remaining) || remaining < 1 || remaining > maxReportFiles) throw Error('每批最多添加 ' + maxReportFiles + ' 份文件。')
  const selected = await files.choose(kind, remaining)
  if (selected.length > remaining) throw Error('本批还可添加 ' + remaining + ' 份文件，请重新选择。')
  for (const file of selected) {
    if (!Number.isSafeInteger(file.size) || file.size < 1 || file.size > maxReportBytes) throw Error('单份文件须有内容且不超过 8 MiB。')
    if (!acceptsReport(kind, file.type)) {
      throw Error('请选择 PDF 或 JPEG、PNG、WebP 照片。')
    }
  }
  return selected
}

export function prepareReportFile(file, { imaging = false } = {}) {
  if (imaging && !file.type.startsWith('image/')) throw Error('CT 或核磁请单独选择图片。')
  return files.prepare(file, imaging)
}

export async function uploadOriginal(file, alive = () => true) {
  return uploadReportSource({
    name: file.name, type: file.type, original: await files.bytes(file),
    confirmRepeat: name => new Promise((resolve, reject) => uni.showModal({
      title: '已导入相同 PDF', content: name + ' 的原件已保存。是否复用原件再次导入？',
      confirmText: '再次导入', cancelText: '跳过', success: result => resolve(result.confirm), fail: reject,
    })),
    checkActive() { if (!alive()) throw Error('已取消来源上传。') },
    send(path, method, body, contentType) {
      return request(path, body, method, { headers: contentType ? { 'Content-Type': contentType } : {} })
    },
    thumbnail: () => files.thumbnail(file),
  })
}

export async function recognizeFile({ source, prepared, provider, onProgress }) {
  const path = '/api/import/draft?provider=' + encodeURIComponent(provider) + '&consent=true&id=' + encodeURIComponent(source.id)
  const options = { headers: { 'Content-Type': prepared.type }, timeout: 600000, onProgress }
  return request(path, prepared.body || undefined, 'POST', options)
}

export function previewReportFile(source) {
  return files.preview(source, () => request(sourceReadPath(source.id, source.sourcePage), undefined, 'GET', { responseType: 'arraybuffer' }))
}
