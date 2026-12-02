import { isImagingPhoto } from '../../services/report-files-types.js'

export function queueRow(file, key, imaging = isImagingPhoto(file)) {
  return { key, file, imaging, state: 'ready', active: false, source: null, draft: null, attempted: false,
    progress: null, sendSize: 0, error: '', reviewText: '', readingText: false }
}

export function runAvailable(rows, maximum, run) {
  let remaining = maximum - rows.filter(row => row.active).length
  for (const row of rows) {
    if (remaining <= 0) break
    if (row.state !== 'queued') continue
    row.active = true
    remaining--
    void run(row)
  }
}

export async function recognizeRow(row, { provider, alive, pending, prepare, upload, recognize, wait }) {
  row.error = ''
  row.progress = null
  if (row.attempted && row.source) {
    row.state = 'checking'
    try {
      const saved = await pending(row.source.id)
      if (!alive()) return
      if (!saved.metrics?.length) throw Error('待确认表单没有指标。')
      row.draft = saved
      row.state = 'done'
      return
    } catch (error) {
      if (error.status !== 404) throw error
    }
  }
  if (!alive()) return
  row.state = 'preparing'
  const prepared = await prepare(row.file, { imaging: row.imaging })
  if (!alive()) return
  row.sendSize = prepared.size
  if (!row.source) {
    row.state = 'uploading'
    try {
      row.source = await upload(row.file, alive)
    } catch (error) {
      if (!error.duplicateSkipped) throw error
      row.state = 'skipped'
      return
    }
  }
  while (alive()) {
    row.state = 'recognizing'
    row.attempted = true
    try {
      const draft = await recognize({
        file: row.file, source: row.source, prepared, provider,
        onProgress(progress) { if (alive()) row.progress = progress },
      })
      if (!alive()) return
      if (!draft.metrics?.length) throw Error('未识别到指标，请对照原件检查。')
      row.draft = draft
      row.state = 'done'
      return
    } catch (error) {
      if (!error.importRetrySeconds) throw error
      row.state = 'waiting'
      await wait(error.importRetrySeconds * 1000)
    }
  }
}
