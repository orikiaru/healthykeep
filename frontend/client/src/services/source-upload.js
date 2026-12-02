import { PDFDocument } from 'pdf-lib'
import { maxReportBytes, pdfType } from './report-files-types.js'

async function openPdf(original) {
  const bytes = typeof original.arrayBuffer === 'function' ? await original.arrayBuffer() : original
  try {
    const document = await PDFDocument.load(bytes, { updateMetadata: false })
    const count = document.getPageCount()
    if (!Number.isSafeInteger(count) || count < 1 || count > 0xffffffff) throw Error()
    return document
  } catch {
    throw Error('无法拆分 PDF，请选择可打开且未加密的原件。')
  }
}

async function copyPage(document, index) {
  const single = await PDFDocument.create({ updateMetadata: false })
  const [page] = await single.copyPages(document, [index])
  single.addPage(page)
  const bytes = await single.save()
  return bytes.byteLength === bytes.buffer.byteLength ? bytes.buffer : bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength)
}

export async function uploadReportSource({ name, type, original, send, thumbnail, checkActive }) {
  checkActive()
  const document = type === pdfType ? await openPdf(original) : null
  const pages = document?.getPageCount() || 0
  async function stage(pageCount) {
    checkActive()
    let path = '/api/report/source?name=' + encodeURIComponent(name)
    if (pageCount) path += '&pages=' + pageCount
    // Collect the ID even when the user leaves while the original POST is in progress.
    const saved = await send(path, 'POST', original, type)
    const id = Number(saved.sourceId)
    if (!Number.isSafeInteger(id) || id <= 0) throw Error('来源保存失败，请重试。')
    return { id, name, mimeType: type, hasThumbnail: Boolean(saved.hasThumbnail) }
  }
  const discard = id => send('/api/report/source?id=' + id, 'DELETE')
  let source = await stage(pages)
  try {
    checkActive()
    for (let page = 1; page <= pages; page++) {
      const body = pages === 1 ? original : await copyPage(document, page - 1)
      checkActive()
      if ((body.byteLength ?? body.size) > maxReportBytes) {
        // A rewritten page can exceed the HTTP upload limit even though its original fits.
        await discard(source.id)
        source = null
        source = await stage(0)
        break
      }
      const result = await send('/api/report/source?page=' + page + '&id=' + source.id, 'PUT', body, pdfType)
      if (!result?.saved) throw Error('PDF 第 ' + page + ' 页保存未确认，请重试。')
      checkActive()
    }
    checkActive()
    if (!source.hasThumbnail) {
      try {
        const image = await thumbnail()
        checkActive()
        if (image) {
          await send('/api/report/source/thumbnail?id=' + source.id, 'PUT', image, 'image/jpeg')
          source.hasThumbnail = true
        }
      } catch (error) {
        checkActive()
        if (error.status === 401 || error.status === 403) throw error
      }
    }
    checkActive()
    return source
  } catch (error) {
    if (source) {
      try {
        await discard(source.id)
      } catch {
        throw Error((error.message || '来源保存失败。') + ' 暂存来源清理未确认。')
      }
    }
    throw error
  }
}
