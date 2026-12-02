export const sexOptions = [
  { value: 'unknown', label: '未填写' }, { value: 'male', label: '男' }, { value: 'female', label: '女' },
]
export const scopeOptions = [
  { value: 'all', label: '男女通用' }, { value: 'male', label: '仅男性' }, { value: 'female', label: '仅女性' },
]
export const policyOptions = [
  { value: 'numeric', label: '数值' }, { value: 'qualitative', label: '定性' }, { value: 'pressure', label: '血压' },
]
export function modelOptions(providers) {
  return providers.map(value => ({ value, label: value === 'GPT' ? 'ChatGPT' : value }))
}
export function targetOptions(standards) {
  return [{ value: '', label: '请选择' }, { value: '#new', label: '新建标准项目' }].concat(standards.map(item => ({
    value: item.code, label: [item.group + ' / ' + item.name, (item.units || []).join('、'),
      (scopeOptions.find(scope => scope.value === item.sexScope) || scopeOptions[0]).label].filter(Boolean).join(' · '),
  })))
}
