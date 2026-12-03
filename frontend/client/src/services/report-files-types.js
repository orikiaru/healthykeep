export const maxReportFiles = 10
export const maxReportBytes = 8 * 1024 * 1024
export const imageTypes = ['image/jpeg', 'image/png', 'image/webp']
export const pdfType = 'application/pdf'
export const reportTypes = [pdfType, ...imageTypes]

export function documentRoutes(archive) {
  const legacy = archive.documentProviders || []
  return {
    images: archive.imageProviders ?? legacy,
    pdf: archive.pdfProviders ?? legacy,
  }
}

export function providersForFiles(routes, types) {
  if (!types.length) return [...new Set([...routes.images, ...routes.pdf])]
  if (types.some(type => !reportTypes.includes(type))) return []
  const needsPdf = types.includes(pdfType)
  if (needsPdf && types.some(type => imageTypes.includes(type))) {
    return routes.images.filter(id => routes.pdf.includes(id))
  }
  return needsPdf ? routes.pdf : routes.images
}

const mimeByExtension = { pdf: pdfType, jpg: 'image/jpeg', jpeg: 'image/jpeg', png: 'image/png', webp: 'image/webp' }

export function fileMimeType(name) {
  return mimeByExtension[String(name || '').split('.').pop().toLowerCase()] || ''
}

export function acceptsReport(kind, mime) {
  if (kind === 'pdf') return mime === pdfType
  if (kind === 'image') return imageTypes.includes(mime)
  return kind === 'mixed' && reportTypes.includes(mime)
}

export function isImagingPhoto(file) {
  return file.type.startsWith('image/') && /(?:^|[^a-z0-9])(?:ct|mri)(?:[^a-z0-9]|$)|核磁|磁共振/i.test(file.name)
}

export function originalFiles(sources = []) {
  const seen = new Set()
  return sources.filter(source => {
    if (!source.fileId) return true
    if (seen.has(source.fileId)) return false
    seen.add(source.fileId)
    return true
  })
}

export function sourceReadPath(id, page = 0) {
  const path = '/api/report/source?id=' + encodeURIComponent(id)
  return Number.isSafeInteger(page) && page > 0 ? path + '&page=' + page : path
}
