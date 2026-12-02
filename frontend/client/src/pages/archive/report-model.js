export const reportColumns = ['项目', '本次结果', '上次结果', '变化', '参考值']
export const sexOptions = [
  { value: 'unknown', label: '未填写' },
  { value: 'male', label: '男' },
  { value: 'female', label: '女' },
]

export function groupComparisons(rows = []) {
  const sections = new Map()
  for (const row of rows) {
    const name = row.section || '其他检查'
    if (!sections.has(name)) sections.set(name, { name, rows: [] })
    sections.get(name).rows.push(row)
  }
  return Array.from(sections.values())
}

export function formatMetric(metric) {
  if (!metric) return '—'
  if (metric.value === '' || metric.value == null) return '待补录'
  return [String(metric.value), metric.unit].filter(Boolean).join(' ')
}

export function formatChange(row) {
  if (row.delta == null || row.delta === '') return row.note || '—'
  return [row.note, String(row.delta), row.current?.unit].filter(Boolean).join(' ')
}

export function sexLabel(value) {
  return (sexOptions.find(option => option.value === value) || sexOptions[0]).label
}
