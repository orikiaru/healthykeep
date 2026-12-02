import { checkedSourceFile, makeThumbnail } from '../../../web/src/report-source.js'
import { prepareReportFile } from '../../../web/src/report-compression.js'
import { readFile } from '../../../web/src/file-reader.js'
import { imageTypes, pdfType, reportTypes } from './report-files-types.js'

export async function choose(kind, remaining) {
  const input = document.createElement('input')
  input.type = 'file'
  input.multiple = remaining > 1
  input.accept = kind === 'pdf' ? pdfType + ',.pdf' : (kind === 'image' ? imageTypes : reportTypes).join(',')
  const selected = await new Promise(resolve => {
    input.onchange = () => resolve(Array.from(input.files || []))
    input.oncancel = () => resolve([])
    input.click()
  })
  return selected.map(value => {
    const blob = checkedSourceFile(value)
    return { name: blob.name, size: blob.size, type: blob.type, blob }
  })
}

export const bytes = file => file.blob.arrayBuffer()

export async function prepare(file, imaging) {
  const blob = await prepareReportFile(file.blob, { preserveDetail: imaging })
  return { body: blob === file.blob ? null : await blob.arrayBuffer(), type: blob.type, size: blob.size }
}

export async function thumbnail(file) {
  const blob = await makeThumbnail(file.blob, new AbortController().signal, '/reader/')
  return blob.arrayBuffer()
}

export const review = (file, progress) => readFile(file.blob, new AbortController().signal, progress, '/reader/')

export async function preview(source, fetchOriginal) {
  const tab = window.open('about:blank', '_blank')
  if (!tab) throw Error('请允许打开原件预览窗口。')
  tab.opener = null
  try {
    const blob = source.blob || new Blob([await fetchOriginal()], { type: source.mimeType })
    const url = URL.createObjectURL(blob)
    tab.location.replace(url)
    setTimeout(() => URL.revokeObjectURL(url), 120000)
  } catch (error) {
    tab.close()
    throw error
  }
}
