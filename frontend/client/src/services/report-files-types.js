export const maxReportFiles = 10
export const maxReportBytes = 8 * 1024 * 1024
export const imageTypes = ['image/jpeg', 'image/png', 'image/webp']
export const pdfType = 'application/pdf'
export const reportTypes = [pdfType, ...imageTypes]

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
