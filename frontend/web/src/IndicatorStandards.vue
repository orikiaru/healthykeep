<script setup>
import { ref, watch } from "vue";
import BatchStandards from "./BatchStandards.vue";
import { useStandardCatalog } from "../../client/src/pages/standards/useStandardCatalog.js";
const props = defineProps({
  providerLabel: { type: Function, required: true },
  admin: Boolean,
  active: { type: Boolean, default: true },
  ruleSource: Object,
  sex: { type: String, default: "unknown" },
  reports: { type: Array, required: true },
  providers: { type: Array, required: true },
  api: { type: Function, required: true },
  saveStandard: { type: Function, required: true },
});
const {
  standards, mode, filter, groupFilter, rawId, inputName, inputUnit,
  provider, consent, suggestion, newTarget, target, group, name,
  units, policy, keywords, sexScope, subjectSex, scopeLabels, removeKeywords, isPrivate, showPrivate, hasPrivate,
  loading, saving, suggesting, batchBusy, message, error, policyLabels,
  groups, visibleGroups, rawItems, existing, chosenKeywords, load, clearSuggestion,
  openMode, selectRaw, selectTarget, togglePrivate, suggest, adoptSuggestion, save
} = useStandardCatalog(props, () => window.scrollTo(0, 0));
const batchView = ref(null);
const showSuggestion = ref(false);
watch(() => props.active, active => {
  if (!active) {
    if (showPrivate.value) togglePrivate();
    showSuggestion.value = false;
    batchView.value?.resetPrivate();
  }
});
watch(suggestion, () => { showSuggestion.value = false; });
</script>

<template>
  <section class="standards-panel">
    <div class="standards-heading">
      <div><h1>指标标准库</h1><p>{{ admin ? "维护体检项目的分组、标准名称和别名关键词。" : "可查看标准项目和别名关键词。仅管理员可修改。" }}</p></div>
    </div>
    <div v-if="admin" class="standards-actions">
      <button type="button" :aria-pressed="mode === 'browse'" :disabled="saving || loading || batchBusy" @click="openMode('browse')">浏览标准库</button>
      <button type="button" :aria-pressed="mode === 'create'" :disabled="saving || loading || batchBusy" @click="openMode('create')">新建标准项目</button>
      <button type="button" :aria-pressed="mode === 'match'" :disabled="saving || loading || batchBusy" @click="openMode('match')">归类检查关键词</button>
      <button type="button" :aria-pressed="mode === 'batch'" :disabled="saving || loading || batchBusy" @click="openMode('batch')">批量归类</button>
    </div>
    <p v-if="message" role="status">{{ message }}</p>
    <p v-if="error" role="alert" class="standards-error">{{ error }}
      <button v-if="mode === 'browse'" type="button" class="quiet" @click="load">重新读取</button>
    </p>
    <p v-if="loading" role="status">正在读取标准库…</p>
    <template v-else-if="mode === 'browse'">
      <div class="standards-filters">
        <label>大分组<select v-model="groupFilter" aria-label="大分组"><option value="">全部分组</option>
          <option v-for="[section] in groups" :key="section">{{ section }}</option>
        </select></label>
        <label>搜索标准库<input v-model="filter" type="search" placeholder="分组、项目名称或关键词" /></label>
      </div>
      <p v-if="!visibleGroups.length && !error">没有符合条件的标准项目。</p>
      <button v-if="hasPrivate" type="button" class="quiet" :aria-expanded="showPrivate" @click="togglePrivate">{{ showPrivate ? "收起隐私标签" : "展开隐私标签" }}</button>
      <section v-for="[section, items] in visibleGroups" :key="section" class="standards-group">
        <h2>{{ section }}</h2>
        <div v-for="item in items" :key="item.code" class="standard-row">
          <div><strong>{{ item.name }}</strong><p>关键词：{{ item.keywords?.join("、") || "暂无" }}</p>
            <small>{{ item.isPrivate ? '隐私标签 · ' : '' }}{{ scopeLabels[item.sexScope || 'all'] }} · {{ policyLabels[item.policy] || item.policy }}<template v-if="item.units?.filter(Boolean).length"> · {{ item.units.filter(Boolean).join("、") }}</template></small></div>
          <button v-if="admin" type="button" class="quiet" :aria-label="'维护' + item.name + '的关键词和适用范围'" @click="openMode('extend', item)">维护项目</button>
        </div>
      </section>
    </template>
    <BatchStandards v-else-if="admin && mode === 'batch'" ref="batchView" :reports="reports" :standards="standards" :providers="providers"
      :provider-label="providerLabel" :api="api" :save-standard="saveStandard" @back="openMode('browse')"
      @busy="batchBusy = $event" @saved="standards = $event.standards || standards" />
    <form v-else-if="admin" class="standard-form" @submit.prevent="save">
      <fieldset :disabled="saving">
        <legend>{{ mode === 'match' ? '归类检查关键词' : mode === 'create' ? '新建标准项目' : '维护标准项目' }}</legend>
        <template v-if="mode === 'match'">
          <label>关键词来源<select v-model="rawId" aria-label="关键词来源" @change="selectRaw">
            <option value="">手动输入</option>
            <optgroup v-if="rawItems.length" label="本人档案中的未匹配项目">
              <option v-for="item in rawItems" :key="item.key" :value="item.key">{{ item.name }} · {{ item.unit || "未记单位" }} · {{ item.day }}</option>
            </optgroup>
          </select></label>
          <div class="standard-fields">
            <label>原始检查名称或关键词<input v-model="inputName" :readonly="!!rawId" required maxlength="80" /></label>
            <label>报告单位（选填）<input v-model="inputUnit" :readonly="!!rawId" maxlength="80" /></label>
          </div>
          <div class="standard-ai">
            <label>关键词所在报告的体检人性别<select v-model="subjectSex" :disabled="!!rawId">
              <option value="unknown">未填写</option><option value="male">男</option><option value="female">女</option>
            </select></label>
            <label v-if="providers.length">推荐模型<select v-model="provider" aria-label="推荐模型" @change="clearSuggestion">
              <option v-for="item in providers" :key="item" :value="item">{{ providerLabel(item) }}</option>
            </select></label>
            <label v-if="providers.length" class="standard-consent"><input v-model="consent" type="checkbox" :disabled="suggesting" />
              同意将检查名称、单位、所选体检人性别和适用标准目录发送给模型</label>
            <button v-if="providers.length" type="button" :disabled="!consent || !inputName.trim() || suggesting" @click="suggest">
              {{ suggesting ? "正在推荐…" : "AI 推荐标签" }}</button>
            <p v-else>尚未配置推荐模型，可以手动选择归类。</p>
            <div v-if="suggestion" class="standard-candidate" aria-live="polite">
              <button v-if="suggestion.isPrivate" type="button" class="quiet" @click="showSuggestion = !showSuggestion">{{ showSuggestion ? "收起隐私标签" : "展开隐私标签" }}</button>
              <template v-if="!suggestion.isPrivate || showSuggestion">
              <h3>AI 推荐{{ suggestion.code ? "已有项目" : "新建项目" }}</h3>
              <dl><dt>大分组</dt><dd>{{ suggestion.group }}</dd><dt>标准小项目</dt><dd>{{ suggestion.name }}</dd>
                <dt>适用范围</dt><dd>{{ scopeLabels[suggestion.sexScope] }}</dd><dt>隐私标签</dt><dd>{{ suggestion.isPrivate ? "是" : "否" }}</dd>
                <dt>拟加入关键词</dt><dd>{{ suggestion.keyword }}</dd></dl>
              <button type="button" @click="adoptSuggestion">采用推荐</button>
              <button type="button" class="quiet" @click="clearSuggestion">放弃推荐</button>
              </template>
              <button v-if="suggestion.isPrivate && !showSuggestion" type="button" class="quiet" @click="clearSuggestion">放弃推荐</button>
            </div>
          </div>
          <button v-if="hasPrivate" type="button" class="quiet" @click="togglePrivate">{{ showPrivate ? "收起隐私标签" : "展开隐私标签" }}</button>
          <label>归入标准项目<select v-model="target" aria-label="归入标准项目" required @change="selectTarget">
            <option value="" disabled>请选择已有项目或新建项目</option><option :value="newTarget">新建标准项目</option>
            <optgroup v-for="[section, items] in groups" :key="section" :label="section">
              <option v-for="item in items" :key="item.code" :value="item.code">{{ item.name }}</option>
            </optgroup>
          </select></label>
        </template>
        <template v-if="target === newTarget">
          <div class="standard-fields">
            <label>大分组<input v-model="group" list="indicator-groups" required maxlength="80" placeholder="选择或输入分组名称" /></label>
            <datalist id="indicator-groups"><option v-for="[section] in groups" :key="section" :value="section" /></datalist>
            <label>标准小项目名称<input v-model="name" required maxlength="80" /></label>
          </div>
          <label>结果类型<select v-model="policy" aria-label="结果类型">
            <option v-for="(label, key) in policyLabels" :key="key" :value="key">{{ label }}</option>
          </select></label>
          <label>适用单位（每行一个，留空表示无单位）<textarea v-model="units" rows="2"></textarea></label>
        </template>
        <p v-else-if="existing"><strong>{{ existing.group }} / {{ existing.name }}</strong><br />
          现有关键词：{{ existing.keywords?.join("、") || "暂无" }}</p>
        <div v-if="mode === 'extend' && existing?.editableKeywords?.length" class="standard-remove">
          <span>勾选要撤回的自定义关键词</span>
          <label v-for="word in existing.editableKeywords" :key="word">
            <input v-model="removeKeywords" type="checkbox" :value="word" />{{ word }}
          </label>
        </div>
        <template v-if="target">
          <label>项目适用范围<select v-model="sexScope">
            <option v-for="(label, key) in scopeLabels" :key="key" :value="key">{{ label }}</option>
          </select></label>
          <label><input v-model="isPrivate" type="checkbox" />隐私标签（默认折叠）</label>
          <p v-if="mode === 'match'">拟加入原始关键词：<strong>{{ inputName }}</strong></p>
          <label>{{ mode === 'match' ? '其他别名关键词（每行一个，选填）' : '别名关键词（每行一个）' }}
            <textarea v-model="keywords" rows="3"></textarea></label>
          <p>保存后将用于所有成员的报告。请核对检查部位、标本和测量条件等限定词。</p>
          <button type="submit" :disabled="saving || suggesting || !!suggestion || (!chosenKeywords.length && !removeKeywords.length && target !== newTarget && sexScope === (existing?.sexScope || 'all') && isPrivate === !!existing?.isPrivate)">{{ saving ? "保存中…" : "确认保存到标准库" }}</button>
        </template>
        <button type="button" class="quiet" @click="openMode('browse')">取消</button>
      </fieldset>
    </form>
  </section>
</template>

<style scoped>
.standards-panel { background: white; border: 1px solid #d4dfda; border-radius: 8px; padding: clamp(16px, 3vw, 32px); overflow-wrap: anywhere; }
.standards-panel h1 { margin: 0 0 6px; }
.standards-panel p { margin: 6px 0 12px; color: #4a6559; }
.standards-actions { display: flex; flex-wrap: wrap; gap: 6px; margin: 20px 0; }
.standards-actions button { background: #eef3f1; color: #275748; }
.standards-actions button[aria-pressed="true"] { background: #00695b; color: white; }
.standards-filters, .standard-fields { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 16px; }
.standards-filters { margin: 20px 0; }
.standards-panel label { display: block; min-width: 0; color: #355448; font-size: 14px; }
.standards-panel input, .standards-panel select, .standards-panel textarea { display: block; width: 100%; min-width: 0; margin: 6px 0 12px; }
.standards-panel textarea { resize: vertical; font: inherit; padding: 9px; border: 1px solid #acbcb6; border-radius: 4px; }
.standards-group h2 { background: #eef3f1; color: #245444; margin: 20px 0 0; padding: 10px 12px; font-size: 17px; }
.standard-row { display: flex; align-items: center; justify-content: space-between; gap: 8px; padding: 12px; border-bottom: 1px solid #e1e9e5; }
.standard-row p { margin: 4px 0; font-size: 14px; }
.standard-row small { color: #526960; }
.standard-row button { flex-shrink: 0; }
.standard-form { margin: 12px 0 0; padding: 0; max-width: 680px; border: 0; }
.standard-form fieldset { border: 0; padding: 0; margin: 0; min-width: 0; }
.standard-form legend, .standard-candidate h3 { font-size: 18px; font-weight: 650; margin: 0 0 14px; padding: 0; }
.standard-ai { margin: 12px 0 20px; padding: 14px; border: 1px solid #d4dfda; border-radius: 6px; }
.standard-ai label.standard-consent { display: flex; align-items: flex-start; gap: 8px; margin: 12px 0; }
.standard-consent input { width: auto; flex-shrink: 0; margin: 4px 0 0; }
.standard-remove { padding: 10px 0; }
.standard-remove span { font-size: 14px; color: #355448; }
.standard-remove label { display: flex; gap: 8px; align-items: center; padding-top: 6px; }
.standard-remove input { width: auto; margin: 0; }
.standard-candidate { margin-top: 14px; padding-top: 14px; border-top: 1px solid #d4dfda; }
.standard-candidate dl { display: grid; grid-template-columns: auto minmax(0, 1fr); gap: 6px 16px; }
.standard-candidate dt { color: #526960; }
.standard-candidate dd { margin: 0; }
.standards-panel .standards-error { color: #9c3727; }
@media (max-width: 560px) {
  .standards-filters, .standard-fields { grid-template-columns: minmax(0, 1fr); gap: 0; }
  .standards-actions button, .standard-row button { padding: 8px; }
  .standard-row { padding-inline: 2px; }
}
</style>
