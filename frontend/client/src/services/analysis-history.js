export function createAnalysisHistory(state, { path, request, onGenerated }) {
  let selection
  let generation = 0

  function select(body) {
    generation++
    selection = body
    Object.assign(state, { historyId: 0, checked: false, pending: '', summary: '', error: '' })
    if (selection) return check()
  }

  async function run(action, operation) {
    if (!selection || state.pending) return
    const ticket = generation
    state.pending = action
    state.error = ''
    const current = () => ticket === generation
    try {
      await operation(current)
    } catch (error) {
      if (current()) state.error = error.message
    } finally {
      if (current()) state.pending = ''
    }
  }

  function check() {
    return run('check', async current => {
      const match = await request(path + '/history', selection)
      if (!current()) return
      if (typeof match.cached !== 'boolean' || (match.cached && !(match.historyId > 0))) {
        throw Error('历史记录信息不完整，请重试。')
      }
      state.historyId = match.cached ? match.historyId : 0
      state.checked = true
    })
  }

  function view() {
    if (!state.historyId) return
    return run('view', async current => {
      const result = await request('/api/analysis/detail?id=' + encodeURIComponent(state.historyId))
      if (current()) state.summary = result.summary
    })
  }

  function generate(regenerate, confirm) {
    if (!state.checked || regenerate !== Boolean(state.historyId)) return
    return run('confirm', async current => {
      if (!await confirm() || !current()) return
      state.pending = 'generate'
      const body = { ...selection, consent: true }
      if (regenerate) body.regenerate = true
      const result = await request(path, body)
      if (!current()) return
      state.summary = result.summary
      state.historyId = result.historyId
      if (!result.cached) onGenerated?.()
    })
  }

  select(null)
  return { select, check, view, generate }
}
