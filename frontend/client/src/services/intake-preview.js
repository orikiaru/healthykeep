import { computed, ref, watch } from 'vue'

export function useIntakePreview(day, sex, metrics, send) {
  const result = ref(null)
  const error = ref('')
  const loading = ref(false)
  const body = computed(() => ({
    day: day.value, sex: sex.value,
    metrics: metrics.value.filter(row => row.name.trim()).map(row => ({
      name: row.name.trim(), value: String(row.value ?? '').trim(), unit: row.unit.trim(),
      reference: row.reference.trim(), sourceId: Math.max(0, row.sourceId || 0), sourcePage: row.sourcePage || 0,
    })),
  }))
  let generation = 0
  watch(body, () => {
    generation++
    result.value = null
    error.value = ''
    loading.value = false
  }, { flush: 'sync' })
  async function preview() {
    const current = ++generation
    loading.value = true
    error.value = ''
    try {
      const data = await send(body.value)
      if (current === generation) result.value = data
    } catch (cause) {
      if (current === generation) error.value = cause.message
    } finally {
      if (current === generation) loading.value = false
    }
  }
  return { result, error, loading, preview }
}

export function readingLabel(metric) {
  const fields = [metric.value || '—', metric.unit, metric.reference && '参考 ' + metric.reference,
    metric.sourcePage && '第 ' + metric.sourcePage + ' 页']
  return fields.filter(Boolean).join(' · ')
}
