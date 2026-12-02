import { request } from './session.js'
import { acceptsReport, maxReportBytes, maxReportFiles } from './report-files-types.js'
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

export async function uploadOriginal(file) {
  const path = '/api/report/source?name=' + encodeURIComponent(file.name)
  const saved = await request(path, await files.bytes(file), 'POST', { headers: { 'Content-Type': file.type } })
  const id = Number(saved.sourceId)
  if (!Number.isSafeInteger(id) || id <= 0) throw Error('来源保存失败，请重试。')
  const source = { id, name: file.name, mimeType: file.type, hasThumbnail: Boolean(saved.hasThumbnail) }
  if (!source.hasThumbnail) {
    try {
      const thumb = await files.thumbnail(file)
      if (thumb) {
        await request('/api/report/source/thumbnail?id=' + id, thumb, 'PUT', { headers: { 'Content-Type': 'image/jpeg' } })
        source.hasThumbnail = true
      }
    } catch (error) {
      if (error.status === 401 || error.status === 403) throw error
    }
  }
  return source
}

export async function recognizeFile({ source, prepared, provider, onProgress }) {
  const path = '/api/import/draft?provider=' + encodeURIComponent(provider) + '&consent=true&id=' + encodeURIComponent(source.id)
  const options = { headers: { 'Content-Type': prepared.type }, timeout: 600000, onProgress }
  return request(path, prepared.body || undefined, 'POST', options)
}

export function previewReportFile(source) {
  return files.preview(source, () => request('/api/report/source?id=' + encodeURIComponent(source.id), undefined, 'GET', { responseType: 'arraybuffer' }))
}
