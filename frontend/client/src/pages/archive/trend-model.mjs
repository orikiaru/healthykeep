import { referenceLines, resolveReferences } from '../../../../web/src/trend-references.mjs'

const width = 300
const height = 72
const isRecorded = metric => metric?.value != null && String(metric.value).trim() !== ''

export function trendHistoryData(reports, row, throughDay) {
  const code = (row.current || row.previous)?.code
  const eligible = reports.filter(report => report.day <= throughDay).sort((a, b) => a.day.localeCompare(b.day))
  const sex = eligible[eligible.length - 1]?.sex || 'unknown'
  const visible = (metric, report) => !metric.sexRestricted || (report.sex || 'unknown') === sex
  const history = eligible.map(report => ({
    day: report.day, sex: report.sex || 'unknown', time: Date.parse(report.day + 'T00:00:00Z'),
    metric: report.metrics.find(metric => code && metric.code === code && visible(metric, report)),
  }))
  const observations = history.filter(point => isRecorded(point.metric))
  const eligibleReports = eligible.map(report => ({
    day: report.day, sources: report.sources || [],
    metrics: report.metrics.filter(metric => visible(metric, report) && isRecorded(metric)),
  })).filter(report => report.metrics.length)
  const sources = new Map()
  for (const report of eligibleReports) {
    for (const metric of report.metrics) {
      const id = Number(metric.sourceId)
      if (!id) continue
      if (!sources.has(id)) {
        const source = report.sources.find(file => Number(file.id) === id)
        sources.set(id, { id, days: new Set(), name: source?.name || metric.name + '等指标的导入文件' })
      }
      sources.get(id).days.add(report.day)
    }
  }
  const files = Array.from(sources.values(), source => ({ id: source.id, name: source.name, day: Array.from(source.days).join('、') }))
  return { code, history, observations, eligibleReports, files }
}

export function trendData(reports, row, throughDay) {
  const data = trendHistoryData(reports, row, throughDay)
  const panels = trendPanels(data.history, row.name, row.policy === 'pressure' || data.code === 'bp')
  const borrowed = new Map()
  for (const panel of panels) {
    for (const item of panel.resolved) {
      if (item.source?.values && item.source.day !== item.day) borrowed.set(item.day, item.source)
    }
  }
  return { ...data, panels, borrowed }
}

function trendPanels(history, name, pressureMetric) {
  const groups = new Map()
  history.forEach((point, index) => {
    if (!isRecorded(point.metric)) return
    const { unit = '', parsed } = point.metric
    const pressure = pressureMetric && parsed?.kind !== 'number'
    const key = JSON.stringify([unit, pressure])
    if (!groups.has(key)) groups.set(key, { key, unit, pressure, rows: [],
      lines: (pressure ? ['收缩压', '舒张压'] : [name]).map(label => ({ label, points: [] })) })
    const group = groups.get(key)
    group.rows.push({ ...point, index })
    if (pressure ? parsed?.kind !== 'pair' : parsed?.kind !== 'number') return
    const readings = pressure ? [parsed.systolic, parsed.diastolic] : [parsed.number]
    readings.forEach((value, channel) => {
      if (value != null && String(value).trim() !== '' && Number.isFinite(Number(value))) {
        group.lines[channel].points.push({ index, day: point.day, time: point.time, value: Number(value) })
      }
    })
  })
  return Array.from(groups.values()).flatMap(group => {
    const resolved = resolveReferences(group.rows, group.unit, group.pressure)
    const values = group.lines.flatMap(line => line.points.map(point => point.value))
    for (const row of resolved) values.push(...Object.values(row.source?.values || {}))
    if (!values.length) return []
    const low = values.reduce((a, b) => Math.min(a, b))
    const high = values.reduce((a, b) => Math.max(a, b))
    const first = history[0], last = history[history.length - 1]
    const x = time => last.time === first.time ? width / 2 : 8 + (width - 16) * (time - first.time) / (last.time - first.time)
    const y = value => high === low ? height / 2 : height - 8 - (height - 16) * (value - low) / (high - low)
    const references = referenceLines(resolved, x, y)
    for (const line of group.lines) {
      line.segments = []
      const path = []
      let previous
      for (const point of line.points) {
        point.x = x(point.time)
        point.y = y(point.value)
        const connect = previous && previous.index + 1 === point.index
        if (connect) line.segments.push([previous.x, previous.y, point.x, point.y])
        path.push((connect ? 'L' : 'M') + point.x + ' ' + point.y)
        previous = point
      }
      line.path = path.join(' ')
    }
    return [{ key: group.key, unit: group.unit, low, high, from: first.day, to: last.day, resolved, lines: group.lines, references }]
  })
}

export function panelFigure(panel) {
  const series = panel.references.map(line => {
    const color = line.label.endsWith('上限') ? '#a55922' : line.label.endsWith('下限') ? '#396a9b' : '#765995'
    return figureSeries(line, color, true)
  })
  panel.lines.forEach((line, index) => {
    if (line.points.length) series.push(figureSeries(line, index ? '#89592f' : '#21685d', false))
  })
  return { key: panel.key, unit: panel.unit, low: panel.low, high: panel.high, from: panel.from, to: panel.to, series }
}

function figureSeries(line, color, reference) {
  const stroke = reference ? (line.label.startsWith('舒张压') ? 'dotted' : 'dashed') : 'solid'
  return {
    label: line.label, color, reference, stroke,
    segments: line.segments.filter(([x, y, endX, endY]) => x !== endX || y !== endY).map(([x, y, endX, endY]) => {
      const dx = endX - x, dy = endY - y
      return 'left:' + 100 * x / width + '%;top:' + 100 * y / height + '%;width:' +
        100 * Math.hypot(dx, dy) / width + '%;transform:rotate(' + Math.atan2(dy, dx) + 'rad);border-top:2px ' + stroke + ' ' + color
    }),
    points: line.points.map(point => ({
      day: point.day, value: point.value,
      style: 'left:' + 100 * point.x / width + '%;top:' + 100 * point.y / height + '%;border-color:' + color +
        ';background:' + (reference && point.source.day !== point.day ? '#fff' : color),
    })),
  }
}

export function contextReports(data, scope, days, files) {
  if (scope === 'report') return data.eligibleReports.filter(report => days.includes(report.day))
  if (scope !== 'source') return []
  return data.eligibleReports.map(report => ({
    day: report.day, metrics: report.metrics.filter(metric => files.includes(Number(metric.sourceId))),
  })).filter(report => report.metrics.length)
}

export function trendRequestBody({ code, throughDay, provider, consent, scope, days, sourceIds }) {
  const body = { code, throughDay, provider, consent, scope }
  if (scope === 'report') body.days = days.slice()
  if (scope === 'source') body.sourceIds = sourceIds.slice()
  return body
}
