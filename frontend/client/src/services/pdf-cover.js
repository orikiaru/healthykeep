import { PDFArray, PDFDocument, PDFName, PDFRawStream, decodePDFRawStream } from 'pdf-lib'

// Some scanners paint a page as one JPEG. For other layouts the device shows
// the PDF marker instead of displaying an unrelated image from the document.
export async function scannedCover(bytes) {
  const document = await PDFDocument.load(bytes, { updateMetadata: false })
  const page = document.getPage(0)
  if (page.getRotation().angle || page.node.Annots()?.size()) return null
  const contents = page.node.Contents()
  const streams = contents instanceof PDFArray ? contents.asArray() : [contents]
  let text = ''
  for (const item of streams) {
    const stream = document.context.lookup(item)
    if (!(stream instanceof PDFRawStream)) return null
    const decoded = decodePDFRawStream(stream).getBytes(8193 - text.length)
    if (decoded.length + text.length > 8192) return null
    text += String.fromCharCode(...decoded) + ' '
  }
  const tokens = text.trim().split(/\s+/)
  const stack = []
  let matrix = [1, 1, 0, 0], resource = '', position = 0
  const box = page.getCropBox()
  while (position < tokens.length) {
    const token = tokens[position++]
    if (token === 'q') stack.push(matrix.slice())
    else if (token === 'Q' && stack.length) matrix = stack.pop()
    else if (token.startsWith('/') && tokens[position++] === 'Do' && !resource) {
      const expected = [box.width, box.height, box.x, box.y]
      if (matrix.some((value, index) => Math.abs(value - expected[index]) > 0.1)) return null
      resource = token.slice(1)
    } else {
      const values = tokens.slice(position - 1, position + 5).map(Number)
      if (values.length !== 6 || !values.every(Number.isFinite) || values[1] || values[2] ||
          values[0] <= 0 || values[3] <= 0 || tokens[position + 5] !== 'cm') return null
      matrix = [matrix[0] * values[0], matrix[1] * values[3],
        matrix[2] + matrix[0] * values[4], matrix[3] + matrix[1] * values[5]]
      position += 6
    }
  }
  if (!resource || stack.length) return null
  const images = page.node.Resources()?.lookup(PDFName.of('XObject'))
  const image = images?.lookup(PDFName.of(resource))
  if (!(image instanceof PDFRawStream)) return null
  const get = name => image.dict.lookup(PDFName.of(name))?.toString()
  if (get('Subtype') !== '/Image' || get('Filter') !== '/DCTDecode' ||
      !['/DeviceGray', '/DeviceRGB'].includes(get('ColorSpace')) ||
      ['Mask', 'SMask', 'Decode', 'DecodeParms', 'ImageMask'].some(get)) return null
  const ratio = Number(get('Width')) / Number(get('Height'))
  return Math.abs(ratio / (box.width / box.height) - 1) < 0.01 ? image.contents : null
}
