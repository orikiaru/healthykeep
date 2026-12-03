<script setup>
import { computed, ref } from "vue";
import { useBatchStandards } from "../../client/src/pages/standards/useBatchStandards.js";
const props = defineProps({reports:Array, standards:Array, providers:Array, providerLabel:Function, api:Function, saveStandard:Function});
const emit = defineEmits(["back", "saved", "busy"]);
const {
  rows, provider, consent, working, message, labels, remaining,
  selected, conflicting, invalid, choose, requestSuggestions, save
} = useBatchStandards(props, emit);
const showPrivate = ref(false);
const hasPrivate = computed(() => props.standards.some(item => item.isPrivate) || rows.value.some(row => row.isPrivate || row.sourcePrivate));
function resetPrivate() { if (showPrivate.value) togglePrivate() }
defineExpose({ resetPrivate })
function togglePrivate() {
  showPrivate.value = !showPrivate.value;
  if (!showPrivate.value) for (const row of rows.value) if (row.isPrivate || row.sourcePrivate) row.selected = false;
}
</script>

<template>
  <section class="batch-standards">
    <h2>批量归类未匹配项目</h2>
    <p>仅处理当前档案中的项目。保存会修改全体成员共用的名称关键词；同名不同单位无法分别归类，请核对标本、单位和适用性别。</p>
    <p v-if="!rows.length">当前档案没有未匹配项目。</p>
    <fieldset :disabled="working">
      <div v-if="rows.length && providers.length" class="batch-ai">
        <label>推荐模型<select v-model="provider" @change="consent = false"><option v-for="item in providers" :key="item" :value="item">{{ providerLabel(item) }}</option></select></label>
        <label><input v-model="consent" type="checkbox" />同意将余项的检查名称、单位、体检人性别和适用标准目录发送给模型</label>
        <button type="button" :disabled="!consent || !remaining.length" @click="requestSuggestions">AI 推荐余项（{{ remaining.length }} 次请求）</button>
      </div>
      <button v-if="rows.some(row => row.reliable && !row.done)" type="button" @click="rows.forEach(row => { if (row.reliable && !row.done) row.selected = true; })">选择全部可采用建议</button>
      <button v-if="hasPrivate" type="button" class="quiet" @click="togglePrivate">{{ showPrivate ? "收起隐私标签" : "展开隐私标签" }}</button>
      <article v-for="row in rows" :key="row.id" class="batch-row">
        <template v-if="(!row.isPrivate && !row.sourcePrivate) || showPrivate">
        <h3>{{ row.name }} · {{ row.unit || '未记单位' }} · {{ labels[row.sex] || '未填写' }} · {{ row.count }} 次</h3>
        <p>{{ row.reason }}<span v-if="row.conflict">；同名项目有不同单位，名称归类对所有单位生效。</span></p>
        <p v-if="row.error" role="alert">{{ row.error }}</p><p v-if="row.done" role="status">已保存</p>
        <template v-else>
          <p>建议隐私标签：{{ row.isPrivate ? "是" : "否" }}</p>
          <label>归类目标<select v-model="row.target" :aria-label="'归类目标 ' + row.name + ' ' + row.unit + ' ' + row.sex" @change="choose(row)">
            <option value="">请选择</option><option value="#new">新建标准项目</option>
            <option v-for="item in standards.filter(item => showPrivate || !item.isPrivate)" :key="item.code" :value="item.code">{{ item.group }} / {{ item.name }} · {{ (item.units || []).join('、') }} · {{ item.sexScope || 'all' }}</option>
          </select></label>
          <template v-if="row.target === '#new'">
            <label>大分组<input v-model="row.group" :aria-label="'大分组 ' + row.name + ' ' + row.unit" /></label>
            <label>标准小项目名称<input v-model="row.standardName" :aria-label="'标准名称 ' + row.name + ' ' + row.unit" /></label>
            <label>结果类型<select v-model="row.policy"><option value="numeric">数值</option><option value="qualitative">定性</option><option value="pressure">血压</option></select></label>
            <label>适用单位（每行一个）<textarea v-model="row.units" rows="2"></textarea></label>
            <label><input v-model="row.isPrivate" type="checkbox" />隐私标签</label>
            <label>项目适用范围<select v-model="row.sexScope"><option value="all">男女通用</option><option value="male">仅男性</option><option value="female">仅女性</option></select></label>
          </template>
          <label><input v-model="row.selected" type="checkbox" :disabled="!row.target" :aria-label="'确认归类 ' + row.name + ' ' + row.unit + ' ' + row.sex" />确认该项目</label>
        </template>
        </template><p v-else>隐私标签已折叠</p>
      </article>
      <p v-if="conflicting.size" role="alert">同名项目不能分别归入不同标准，且关键词不能与其他标准重复；请先检查现有标准。</p>
      <p v-if="invalid" role="alert">请完整填写所选新标准的分组和名称。</p>
      <button v-if="rows.length" type="button" :disabled="!selected.length || invalid || !!conflicting.size" @click="save">确认保存所选项目（{{ selected.length }}）</button>
      <button type="button" class="quiet" @click="emit('back')">返回标准库</button>
    </fieldset>
    <p v-if="message" role="status">{{ message }}</p>
  </section>
</template>
<style scoped>
.batch-standards fieldset { border:0; padding:0; min-width:0; }
.batch-standards input[type=checkbox] { display:inline-block; width:auto; margin-right:.5em; }
.batch-ai,.batch-row { border:1px solid #d4dfda; padding:1rem; margin:.75rem 0; }
.batch-row h3 { margin:0 0 .5rem; font-size:1rem; }
.batch-row select,.batch-row input:not([type=checkbox]),.batch-row textarea,.batch-ai select { display:block; max-width:100%; width:100%; margin:.3rem 0 .7rem; }
.batch-row p { margin:.3rem 0; }
</style>
