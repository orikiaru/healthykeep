import { acceptsReport, fileMimeType, maxReportBytes, pdfType, reportTypes } from './report-files-types.js'

let picking = false
let iosDelegate

function iosDocuments(kind, remaining) {
  const ios = plus.ios
  return new Promise((resolve, reject) => {
    const types = kind === 'pdf' ? ['com.adobe.pdf'] : ['com.adobe.pdf', 'public.jpeg', 'public.png', 'org.webmproject.webp']
    const picker = ios.invoke(ios.newObject('UIDocumentPickerViewController'),
      'initWithDocumentTypes:inMode:', types, 0)
    function complete(urls) {
      try {
        const selected = Array.isArray(urls) ? urls : Array.from(
          { length: Number(ios.invoke(urls, 'count')) }, (_, index) => ios.invoke(urls, 'objectAtIndex:', index))
        if (selected.length > remaining) throw Error('本批还可添加 ' + remaining + ' 份文件，请重新选择。')
        resolve(selected.map(url => ({
          path: String(ios.invoke(url, 'absoluteString')),
          name: String(ios.invoke(url, 'lastPathComponent')),
        })))
      } catch (error) { reject(error) }
      finally { iosDelegate = null }
    }
    iosDelegate = ios.implements('UIDocumentPickerDelegate', {
      'documentPicker:didPickDocumentsAtURLs:': (_picker, urls) => complete(urls),
      'documentPicker:didPickDocumentAtURL:': (_picker, url) => complete([url]),
      'documentPickerWasCancelled:': () => { iosDelegate = null; resolve([]) },
    })
    ios.invoke(picker, 'setAllowsMultipleSelection:', remaining > 1)
    ios.invoke(picker, 'setModalPresentationStyle:', 0)
    ios.invoke(picker, 'setDelegate:', iosDelegate)
    const window = ios.invoke(ios.currentWebview(), 'window')
    let controller = ios.invoke(window, 'rootViewController')
    if (!controller) { iosDelegate = null; reject(Error('无法打开系统文件选择器。')); return }
    let next
    while ((next = ios.invoke(controller, 'presentedViewController'))) controller = next
    ios.invoke(controller, 'presentViewController:animated:completion:', picker, true, null)
  })
}

function copyAndroidDocument(activity, uri, kind) {
  const android = plus.android
  const resolver = activity.getContentResolver()
  const call = android.invoke
  const cursor = call(resolver, 'query', uri, null, null, null, null)
  let name = ''
  try {
    if (cursor && call(cursor, 'moveToFirst')) {
      const nameIndex = call(cursor, 'getColumnIndex', '_display_name')
      const sizeIndex = call(cursor, 'getColumnIndex', '_size')
      if (nameIndex >= 0) name = call(cursor, 'getString', nameIndex)
      if (sizeIndex >= 0 && call(cursor, 'getLong', sizeIndex) > maxReportBytes) throw Error('来源原件超过 8 MiB。')
    }
  } finally { if (cursor) call(cursor, 'close') }
  const reportedType = call(resolver, 'getType', uri)
  const mimeType = !reportedType || reportedType === 'application/octet-stream' ? fileMimeType(name) : reportedType
  if (!acceptsReport(kind, mimeType)) throw Error('请选择 PDF 或 JPEG、PNG、WebP 照片。')
  const extension = mimeType === 'image/jpeg' ? 'jpg' : mimeType.split('/')[1]
  const File = android.importClass('java.io.File')
  const outputFile = File.createTempFile('healthykeep-', '.' + extension, activity.getCacheDir())
  let input, output, size = 0
  try {
    input = call(resolver, 'openInputStream', uri)
    output = android.newObject('java.io.FileOutputStream', outputFile)
    const ReflectArray = android.importClass('java.lang.reflect.Array')
    const Byte = android.importClass('java.lang.Byte')
    const buffer = ReflectArray.newInstance(Byte.TYPE, 65536)
    let count
    while ((count = call(input, 'read', buffer, 0, 65536)) > 0) {
      size += count
      if (size > maxReportBytes) throw Error('来源原件超过 8 MiB。')
      call(output, 'write', buffer, 0, count)
    }
    if (!size) throw Error('请选择有内容的照片或 PDF。')
    return { path: 'file://' + call(outputFile, 'getAbsolutePath'), name: name || '体检报告.' + extension, size, mimeType,
      removeCache: () => call(outputFile, 'delete') }
  } catch (error) {
    call(outputFile, 'delete')
    throw error
  } finally {
    if (output) call(output, 'close')
    if (input) call(input, 'close')
  }
}

function androidDocuments(kind, remaining) {
  const android = plus.android
  const activity = android.runtimeMainActivity()
  const Intent = android.importClass('android.content.Intent')
  const intent = new Intent(Intent.ACTION_OPEN_DOCUMENT)
  intent.addCategory(Intent.CATEGORY_OPENABLE)
  intent.setType(kind === 'pdf' ? pdfType : '*/*')
  if (kind === 'mixed') {
    const Bundle = android.importClass('android.os.Bundle')
    const filter = new Bundle()
    filter.putStringArray(Intent.EXTRA_MIME_TYPES, reportTypes)
    intent.putExtras(filter)
  }
  intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, remaining > 1)
  const requestCode = 7548
  return new Promise((resolve, reject) => {
    const previous = activity.onActivityResult
    activity.onActivityResult = (request, result, data) => {
      if (request !== requestCode) { if (typeof previous === 'function') previous.call(activity, request, result, data); return }
      activity.onActivityResult = previous
      const files = []
      try {
        if (result !== -1 || !data) { resolve([]); return }
        const clip = android.invoke(data, 'getClipData')
        const count = clip ? android.invoke(clip, 'getItemCount') : 1
        if (count > remaining) throw Error('本批还可添加 ' + remaining + ' 份文件，请重新选择。')
        for (let index = 0; index < count; index++) {
          const uri = clip ? android.invoke(android.invoke(clip, 'getItemAt', index), 'getUri') : android.invoke(data, 'getData')
          files.push(copyAndroidDocument(activity, uri, kind))
        }
        resolve(files)
      } catch (error) {
        files.forEach(file => file.removeCache())
        reject(error)
      }
    }
    try { activity.startActivityForResult(intent, requestCode) }
    catch (error) { activity.onActivityResult = previous; reject(error) }
  })
}

export async function chooseAppDocuments(kind, remaining) {
  if (picking) throw Error('请先完成当前文件选择。')
  picking = true
  try {
    if (plus.os.name === 'iOS') return await iosDocuments(kind, remaining)
    return await androidDocuments(kind, remaining)
  } finally { picking = false }
}
