const routePath = '/api/admin/model-routes'

export const connectionFields = [
  { key: 'platformUrl', label: '公共接口地址', url: true },
  { key: 'platformModel', label: '公共模型' },
  { key: 'personalUrl', label: '个人接口地址', url: true },
  { key: 'personalModel', label: '个人模型' },
]

export const capabilityFields = [
  { key: 'images', label: '支持图片' },
  { key: 'pdf', label: '支持 PDF' },
]

export function routeDescription(route) {
  const source = { builtin: '内置线路', static: '配置文件线路', dynamic: '自定义线路' }[route.source] || '模型线路'
  const formats = ['文字', ...capabilityFields.filter(field => route[field.key]).map(field => field.key === 'pdf' ? 'PDF' : '图片')]
  return [source, formats.join(' / '), route.enabled ? '已启用' : '已停用'].join(' · ')
}

export function routeManagerState() {
  return { routes: [], loaded: false, busy: false, draft: null, creating: false, error: '', message: '' }
}

export function manageRoutes(state, request, changed) {
  function failed(error) {
    if (error.status === 401 || error.status === 403) {
      state.routes = []
      state.draft = null
      state.loaded = false
    }
    state.error = error.message
  }

  async function load() {
    if (state.busy) return
    state.busy = true
    state.error = state.message = ''
    try {
      const result = await request(routePath)
      state.routes = result.routes
      state.loaded = true
      state.draft = null
    } catch (error) { failed(error) }
    finally { state.busy = false }
  }

  function edit(route) {
    if (state.busy) return
    state.error = state.message = ''
    state.creating = !route
    state.draft = route ? { ...route } : {
      id: '', platformUrl: '', platformModel: '', personalUrl: '', personalModel: '',
      images: false, pdf: false, enabled: true, revision: 0, source: 'dynamic',
    }
  }

  async function persist(draft, creating) {
    if (!draft || state.busy || !state.loaded) return
    state.busy = true
    state.error = state.message = ''
    try {
      const path = creating ? routePath : routePath + '?id=' + encodeURIComponent(draft.id)
      const saved = await request(path, { ...draft }, creating ? 'POST' : 'PUT')
      const index = state.routes.findIndex(route => route.id === saved.id)
      if (index < 0) state.routes.push(saved)
      else state.routes.splice(index, 1, saved)
      state.draft = null
      state.message = '已保存线路 ' + saved.id
      changed?.()
    } catch (error) { failed(error) }
    finally { state.busy = false }
  }

  function toggle(route) { return persist({ ...route, enabled: !route.enabled }, false) }
  function save() { return persist(state.draft, state.creating) }
  return { load, edit, toggle, save }
}
