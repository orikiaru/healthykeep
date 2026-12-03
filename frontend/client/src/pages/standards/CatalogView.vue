<script setup>
import { computed, provide, ref, watch } from 'vue'
import { request } from '../../services/session.js'
import { useStandardCatalog } from './useStandardCatalog.js'
import { modelOptions, policyOptions, scopeOptions, sexOptions, targetOptions } from './editor-options.js'
import OptionPicker from './OptionPicker.vue'
import BatchView from './BatchView.vue'

defineOptions({ options: { styleIsolation: 'apply-shared' } })
const props = defineProps({ archive: { type: Object, required: true }, sex: String, ruleSource: Object })
const reports = ref(props.archive.reports || [])
let needsRefresh = false
const bridge = {
  get admin() { return Boolean(props.archive.admin) },
  get sex() { return props.sex },
  get ruleSource() { return props.ruleSource },
  get reports() { return reports.value },
  get providers() { return props.archive.providers || [] },
  async api(path, options = {}) {
    if (options.signal?.aborted) throw Error('请求已取消。')
    if (path === '/api/standards/suggest' && !bridge.admin) throw Error('仅管理员可请求拟合建议。')
    return request(path, options.body ? JSON.parse(options.body) : undefined, options.method || 'GET')
  },
  async saveStandard(body, { deferRefresh = false, flush = false } = {}) {
    if (!bridge.admin) throw Error('仅管理员可以修改指标标准库。')
    const result = flush ? {} : await request('/api/admin/standards', body, 'POST')
    if (!flush) needsRefresh = true
    if (deferRefresh || !needsRefresh) return result
    try {
      const latest = await request('/api/archive')
      reports.value = latest.reports
      needsRefresh = false
    } catch { return { ...result, warning: '标准已保存，返回档案时将重新读取。' } }
    return result
  },
}
provide('standardActions', bridge)
const {
  standards, mode, filter, groupFilter, rawId, inputName, inputUnit, provider, consent, suggestion,
  newTarget, target, group, name, units, policy, keywords, sexScope, subjectSex, scopeLabels,
  removeKeywords, isPrivate, showPrivate, hasPrivate, loading, saving, suggesting, batchBusy, message, error, policyLabels, groups,
  visibleGroups, rawItems, existing, chosenKeywords, load, clearSuggestion, openMode, selectRaw,
  selectTarget, togglePrivate, suggest, adoptSuggestion, save,
} = useStandardCatalog(bridge, () => uni.pageScrollTo({ scrollTop: 0, duration: 0 }))
const batchView = ref(null)
function resetPrivate() {
  if (showPrivate.value) togglePrivate()
  showSuggestion.value = false
  batchView.value?.resetPrivate()
}
defineExpose({ resetPrivate })
const showSuggestion = ref(false)
watch(suggestion, () => { showSuggestion.value = false })
const modes = [
  { value: 'browse', label: '浏览标准库' }, { value: 'create', label: '新建标准项目' },
  { value: 'match', label: '归类检查关键词' }, { value: 'batch', label: '批量归类' },
]
const sectionOptions = computed(() => [{ value: '', label: '全部分组' }].concat(groups.value.map(([value]) => ({ value, label: value }))))
const sections = computed(() => visibleGroups.value.map(([label, items]) => ({ label, items })))
const rawOptions = computed(() => [{ value: '', label: '手动输入' }].concat(rawItems.value.map(item => ({
  value: item.key, label: [item.name, item.unit || '未记单位', item.day].join(' · '),
}))))
const targets = computed(() => targetOptions(standards.value.filter(item => showPrivate.value || !item.isPrivate)))
const models = computed(() => modelOptions(bridge.providers))
const canSave = computed(() => bridge.admin && !saving.value && !suggesting.value && !suggestion.value && target.value &&
  (mode.value !== 'match' || inputName.value.trim()) && (target.value === newTarget ? group.value.trim() && name.value.trim()
    : chosenKeywords.value.length || removeKeywords.value.length || sexScope.value !== (existing.value?.sexScope || 'all') || isPrivate.value !== !!existing.value?.isPrivate))
function saveBatch(result) {
  if (result?.standards) standards.value = result.standards
}
</script>
<template>
  <view class="catalog">
    <view class="muted">{{ archive.admin ? '管理员可维护全体成员共用的标准和关键词。' : '可查看适用的标准和关键词。仅管理员可修改。' }}</view>
    <view v-if="archive.admin" class="actions">
      <button v-for="tab in modes" :key="tab.value" :class="mode === tab.value ? 'client-primary' : 'client-quiet'" :disabled="loading || saving || batchBusy" @click="openMode(tab.value)">{{ tab.label }}</button>
    </view>
    <view v-if="message" class="notice">{{ message }}</view>
    <view v-if="error" class="error">{{ error }} <button v-if="mode === 'browse'" class="client-quiet" @click="load">重新读取</button></view>
    <view v-if="loading">正在读取标准库…</view>
    <template v-else-if="mode === 'browse'">
      <OptionPicker v-model="groupFilter" :options="sectionOptions" label="大分组" />
      <label class="field">搜索标准库<input v-model="filter" class="input" placeholder="分组、项目名称或关键词" /></label>
      <view v-if="!sections.length && !error" class="notice">没有符合条件的标准项目。</view>
      <button v-if="hasPrivate" class="client-quiet" :aria-expanded="showPrivate" @click="togglePrivate">{{ showPrivate ? '收起隐私标签' : '展开隐私标签' }}</button>
      <view v-for="section in sections" :key="section.label">
        <view class="section-title">{{ section.label }}</view>
        <view v-for="item in section.items" :key="item.code" class="catalog-row">
          <view class="fill">
            <text class="bold">{{ item.name }}</text>
            <view>关键词：{{ (item.keywords || []).join('、') || '暂无' }}</view>
            <text class="muted">{{ item.isPrivate ? '隐私标签 · ' : '' }}{{ scopeLabels[item.sexScope || 'all'] }} · {{ policyLabels[item.policy] || item.policy }} {{ (item.units || []).join('、') }}</text>
          </view>
          <button v-if="archive.admin" class="client-quiet" @click="openMode('extend', item)">维护项目</button>
        </view>
      </view>
    </template>
    <BatchView v-else-if="archive.admin && mode === 'batch'" ref="batchView" :standards="standards" @busy="batchBusy = $event" @saved="saveBatch" @back="openMode('browse')" />
    <template v-else-if="archive.admin">
      <view class="heading">{{ mode === 'match' ? '归类检查关键词' : mode === 'create' ? '新建标准项目' : '维护标准项目' }}</view>
      <template v-if="mode === 'match'">
        <OptionPicker v-model="rawId" :options="rawOptions" label="关键词来源" :disabled="saving" @change="selectRaw" />
        <label class="field">原始检查名称或关键词<input class="input" v-model="inputName" :disabled="saving || !!rawId" maxlength="80" /></label>
        <label class="field">报告单位（选填）<input class="input" v-model="inputUnit" :disabled="saving || !!rawId" maxlength="80" /></label>
        <OptionPicker v-model="subjectSex" :options="sexOptions" label="体检人性别" :disabled="saving || !!rawId" />
        <view class="box" v-if="models.length">
          <OptionPicker v-model="provider" :options="models" label="推荐模型" :disabled="saving" @change="clearSuggestion" />
          <checkbox-group @change="consent = $event.detail.value.length > 0"><label class="check"><checkbox value="yes" :checked="consent" :disabled="suggesting || saving" />同意将检查名称、单位、体检人性别和适用标准目录发送给所选模型</label></checkbox-group>
          <button class="client-quiet" :disabled="!consent || !inputName.trim() || saving || suggesting" :loading="suggesting" @click="suggest">AI 推荐标签</button>
          <view v-if="suggestion">
            <button v-if="suggestion.isPrivate" class="client-quiet" @click="showSuggestion = !showSuggestion">{{ showSuggestion ? '收起隐私标签' : '展开隐私标签' }}</button>
            <template v-if="!suggestion.isPrivate || showSuggestion">
            <view class="heading">{{ suggestion.code ? '推荐已有项目' : '推荐新建项目' }}</view>
            <view>{{ suggestion.group }} / {{ suggestion.name }} · {{ scopeLabels[suggestion.sexScope] }}</view>
            <view>拟加入关键词：{{ suggestion.keyword }}</view>
            <view>隐私标签：{{ suggestion.isPrivate ? '是' : '否' }}</view>
            <view class="actions"><button class="client-primary" @click="adoptSuggestion">采用推荐</button><button class="client-quiet" @click="clearSuggestion">放弃推荐</button></view>
            </template>
            <button v-if="suggestion.isPrivate && !showSuggestion" class="client-quiet" @click="clearSuggestion">放弃推荐</button>
          </view>
        </view>
        <button v-if="hasPrivate" class="client-quiet" @click="togglePrivate">{{ showPrivate ? '收起隐私标签' : '展开隐私标签' }}</button>
        <OptionPicker v-model="target" :options="targets" label="归入标准项目" :disabled="saving" @change="selectTarget" />
      </template>
      <template v-if="target === newTarget">
        <label class="field">大分组<input class="input" v-model="group" :disabled="saving" maxlength="80" /></label>
        <label class="field">标准小项目名称<input class="input" v-model="name" :disabled="saving" maxlength="80" /></label>
        <OptionPicker v-model="policy" :options="policyOptions" label="结果类型" :disabled="saving" />
        <label class="field">适用单位（每行一个，留空表示无单位）<textarea class="multi" v-model="units" :disabled="saving" :maxlength="-1" /></label>
      </template>
      <view v-if="existing" class="notice">{{ existing.group }} / {{ existing.name }} · 现有关键词：{{ (existing.keywords || []).join('、') || '暂无' }}</view>
      <checkbox-group v-if="mode === 'extend' && existing && existing.editableKeywords && existing.editableKeywords.length" @change="removeKeywords = $event.detail.value">
        <view>勾选要撤回的自定义关键词</view>
        <label v-for="word in existing.editableKeywords" :key="word" class="check"><checkbox :value="word" :checked="removeKeywords.includes(word)" :disabled="saving" />{{ word }}</label>
      </checkbox-group>
      <template v-if="target">
        <OptionPicker v-model="sexScope" :options="scopeOptions" label="项目适用范围" :disabled="saving" />
        <checkbox-group @change="isPrivate = $event.detail.value.length > 0"><label class="check"><checkbox value="yes" :checked="isPrivate" :disabled="saving" />隐私标签（默认折叠）</label></checkbox-group>
        <view v-if="mode === 'match'">拟加入原始关键词：{{ inputName }}</view>
        <label class="field">别名关键词（每行一个）<textarea class="multi" v-model="keywords" :disabled="saving" :maxlength="-1" /></label>
        <view class="muted">保存后将用于所有成员的报告。</view>
      </template>
      <view class="actions"><button v-if="target" class="client-primary" :disabled="!canSave" @click="save">确认保存到标准库</button><button class="client-quiet" :disabled="saving" @click="openMode('browse')">取消</button></view>
    </template>
  </view>
</template>
<style scoped src="./catalog.css"></style>
