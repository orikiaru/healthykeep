<script setup>
import { computed, inject, ref } from 'vue'
import OptionPicker from './OptionPicker.vue'
import { useBatchStandards } from './useBatchStandards.js'
import { modelOptions, policyOptions, scopeOptions, targetOptions } from './editor-options.js'

defineOptions({ options: { styleIsolation: 'apply-shared' } })
const props = defineProps({ standards: { type: Array, required: true } })
const emit = defineEmits(['back', 'saved', 'busy'])
const actions = inject('standardActions')
const bridge = Object.create(actions)
Object.defineProperty(bridge, 'standards', { get: () => props.standards })
const { rows, provider, consent, working, message, labels, remaining, selected, conflicting, invalid,
  choose, requestSuggestions, save } = useBatchStandards(bridge, emit)
const models = computed(() => modelOptions(bridge.providers))
const showPrivate = ref(false)
const targets = computed(() => targetOptions(props.standards.filter(item => showPrivate.value || !item.isPrivate)))
const hasPrivate = computed(() => props.standards.some(item => item.isPrivate) || rows.value.some(row => row.isPrivate || row.sourcePrivate))
function resetPrivate() { if (showPrivate.value) togglePrivate() }
defineExpose({ resetPrivate })
function togglePrivate() {
  showPrivate.value = !showPrivate.value
  if (!showPrivate.value) for (const row of rows.value) if (row.isPrivate || row.sourcePrivate) row.selected = false
}
const targetNames = computed(() => Object.fromEntries(targets.value.map(option => [option.value, option.label])))
const editingId = ref('')
const reliable = computed(() => rows.value.filter(row => row.reliable && !row.done))
function selectReliable() {
  for (const row of reliable.value) row.selected = true
}
</script>
<template>
  <view>
    <view class="heading">批量归类未匹配项目</view>
    <view class="muted">以下关键词来自当前档案。保存后将用于所有成员的报告，请核对标本、单位和适用性别。</view>
    <view v-if="!rows.length" class="notice">当前档案没有未匹配项目。</view>
    <view v-if="rows.length && models.length" class="box">
      <OptionPicker v-model="provider" :options="models" label="推荐模型" :disabled="working" @change="consent = false" />
      <checkbox-group @change="consent = $event.detail.value.length > 0"><label class="check"><checkbox value="ok" :checked="consent" :disabled="working" />同意将余项的检查名称、单位、体检人性别和适用标准目录发送给所选模型</label></checkbox-group>
      <button class="client-quiet" :disabled="working || !remaining.length || !consent" @click="requestSuggestions">AI 推荐余项（{{ remaining.length }} 次请求）</button>
    </view>
    <button v-if="reliable.length" class="client-quiet" :disabled="working" @click="selectReliable">选择全部可采用建议</button>
    <button v-if="hasPrivate" class="client-quiet" @click="togglePrivate">{{ showPrivate ? '收起隐私标签' : '展开隐私标签' }}</button>
    <view v-for="row in rows" :key="row.id" class="box">
      <template v-if="(!row.isPrivate && !row.sourcePrivate) || showPrivate">
      <view class="bold">{{ row.name }} · {{ row.unit || '未记单位' }} · {{ labels[row.sex] || '未填写' }} · {{ row.count }} 次</view>
      <view class="muted">{{ row.reason }}<text v-if="row.conflict">；同名项目有不同单位，名称归类对所有单位生效。</text></view>
      <view class="error" v-if="row.error">{{ row.error }}</view>
      <view v-if="row.done">已保存</view>
      <template v-else>
        <view class="muted">建议隐私标签：{{ row.isPrivate ? '是' : '否' }}</view>
        <view class="notice">归类目标：{{ row.target === '#new' ? (row.group + ' / ' + row.standardName) : targetNames[row.target] }}</view>
        <button class="client-quiet" :disabled="working" @click="editingId = editingId === row.id ? '' : row.id">{{ editingId === row.id ? '收起' : '调整归类' }}</button>
        <template v-if="editingId === row.id">
          <OptionPicker v-model="row.target" :options="targets" label="归类目标" :disabled="working" @change="choose(row)" />
          <template v-if="row.target === '#new'">
            <label class="field">大分组<input class="input" v-model="row.group" :disabled="working" maxlength="80" /></label>
            <label class="field">标准小项目名称<input class="input" v-model="row.standardName" :disabled="working" maxlength="80" /></label>
            <OptionPicker v-model="row.policy" :options="policyOptions" label="结果类型" :disabled="working" />
            <label class="field">适用单位（每行一个）<textarea class="multi" v-model="row.units" :disabled="working" :maxlength="-1" /></label>
            <OptionPicker v-model="row.sexScope" :options="scopeOptions" label="项目适用范围" :disabled="working" />
            <checkbox-group @change="row.isPrivate = $event.detail.value.length > 0"><label class="check"><checkbox value="yes" :checked="row.isPrivate" :disabled="working" />隐私标签</label></checkbox-group>
          </template>
        </template>
        <checkbox-group @change="row.selected = $event.detail.value.length > 0"><label class="check"><checkbox value="yes" :checked="row.selected" :disabled="working || !row.target" />确认该项目</label></checkbox-group>
      </template>
      </template>
      <view v-else>隐私标签已折叠</view>
    </view>
    <view v-if="conflicting.size" class="error">同名项目不能分别归入不同标准，且关键词不能与其他标准重复。</view>
    <view v-if="invalid" class="error">请完整填写所选新标准的分组和名称。</view>
    <view class="actions">
      <button v-if="rows.length" class="client-primary" :disabled="working || !selected.length || invalid || !!conflicting.size" @click="save">确认保存所选项目（{{ selected.length }}）</button>
      <button class="client-quiet" :disabled="working" @click="emit('back')">返回标准库</button>
    </view>
    <view v-if="message" class="notice">{{ message }}</view>
  </view>
</template>
<style scoped src="./catalog.css"></style>
