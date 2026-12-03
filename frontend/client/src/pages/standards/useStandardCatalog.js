import { computed, onBeforeUnmount, onMounted, ref, watch } from "vue";
import { createScope } from "./standard-request.js";

export function useStandardCatalog(props, scrollToStart) {
  const standards = ref([]), mode = ref("browse"), filter = ref(""), groupFilter = ref("");
  const rawId = ref(""), inputName = ref(""), inputUnit = ref("");
  const provider = ref(""), consent = ref(false), suggestion = ref(null);
  const newTarget = "#new";
  const target = ref(""), group = ref(""), name = ref(""), units = ref("");
  const policy = ref("numeric"), keywords = ref("");
  const sexScope = ref("all"), subjectSex = ref("unknown"), isPrivate = ref(false), showPrivate = ref(false);
  const scopeLabels = { all: "男女通用", male: "仅男性", female: "仅女性" };
  const removeKeywords = ref([]);
  const loading = ref(false), saving = ref(false), suggesting = ref(false), batchBusy = ref(false);
  const message = ref(""), error = ref("");
  const policyLabels = { numeric: "数值", qualitative: "定性", pressure: "血压" };
  const lifetime = createScope();
  let suggestionRequest;

  const groups = computed(() => {
    const grouped = new Map();
    for (const item of standards.value.filter(item => showPrivate.value || !item.isPrivate)) {
      if (!grouped.has(item.group)) grouped.set(item.group, []);
      grouped.get(item.group).push(item);
    }
    return [...grouped].sort(([a], [b]) => a.localeCompare(b, "zh-CN"));
  });
  const visibleGroups = computed(() => {
    const query = filter.value.trim().toLowerCase();
    return groups.value.filter(([section]) => !groupFilter.value || section === groupFilter.value)
      .map(([section, items]) => [section, items.filter(item =>
        [item.group, item.name, ...(item.keywords || [])].some(text => text.toLowerCase().includes(query)))])
      .filter(([, items]) => items.length);
  });
  const hasPrivate = computed(() => standards.value.some(item => item.isPrivate));
  const rawItems = computed(() => {
    const choices = new Map();
    for (const report of props.reports) {
      for (const metric of report.metrics || []) {
        if (!metric.code?.startsWith("raw/")) continue;
        const sex = report.sex || "unknown";
        const key = JSON.stringify([metric.name, metric.unit || "", sex]);
        if (!choices.has(key)) choices.set(key, { key, name: metric.name, unit: metric.unit || "", sex, day: report.day, isPrivate: !!metric.isPrivate });
        else if (metric.isPrivate) choices.get(key).isPrivate = true;
      }
    }
    return [...choices.values()].filter(item => showPrivate.value || !item.isPrivate);
  });
  const existing = computed(() => standards.value.find(item => item.code === target.value));
  function uniqueEntries(values) {
    return [...new Set(values.map(value => value.trim()).filter(Boolean))];
  }
  const chosenKeywords = computed(() => {
    const values = keywords.value.split(/\r?\n/);
    if (mode.value === "match") values.unshift(inputName.value);
    return uniqueEntries(values);
  });
  async function load() {
    loading.value = true;
    error.value = "";
    try {
      const path = props.admin ? "/api/standards" : "/api/standards?sex=" + encodeURIComponent(props.sex || "unknown");
      const result = await props.api(path, { signal: lifetime.signal });
      standards.value = result.standards || [];
    } catch (failure) {
      if (!lifetime.signal.aborted) error.value = "标准库读取失败：" + failure.message;
    } finally {
      loading.value = false;
    }
  }
  onMounted(() => {
    const source = props.ruleSource;
    if (props.admin && source) {
      openMode("match");
      const match = rawItems.value.find(item => item.name === source.name && item.unit === source.unit && item.sex === source.sex);
      if (match) {
        rawId.value = match.key;
        selectRaw();
      } else {
        inputName.value = source.name;
        inputUnit.value = source.unit;
        subjectSex.value = source.sex;
      }
    }
    load();
  });
  watch(() => props.sex, () => { if (!props.admin) load(); });
  function clearSuggestion() {
    suggestionRequest?.abort();
    suggestionRequest = null;
    suggesting.value = consent.value = false;
    suggestion.value = null;
  }
  onBeforeUnmount(() => {
    lifetime.abort();
    clearSuggestion();
  });
  function resetTarget() {
    target.value = group.value = name.value = units.value = keywords.value = "";
    removeKeywords.value = [];
    policy.value = "numeric";
    sexScope.value = "all";
    isPrivate.value = false;
  }
  function openMode(next, item) {
    if (saving.value || batchBusy.value || (next !== "browse" && !props.admin)) return;
    clearSuggestion();
    resetTarget();
    showPrivate.value = false;
    mode.value = next;
    rawId.value = inputName.value = inputUnit.value = "";
    provider.value = props.providers[0] || "";
    subjectSex.value = props.sex || "unknown";
    message.value = error.value = "";
    if (next === "create") target.value = newTarget;
    if (item) {
      target.value = item.code;
      sexScope.value = item.sexScope || "all";
      isPrivate.value = !!item.isPrivate;
      scrollToStart();
    }
  }
  watch([inputName, inputUnit, subjectSex], () => {
    if (mode.value !== "match") return;
    clearSuggestion();
    resetTarget();
    message.value = error.value = "";
  }, { flush: "sync" });
  function selectRaw() {
    const item = rawItems.value.find(row => row.key === rawId.value);
    inputName.value = item?.name || "";
    inputUnit.value = item?.unit || "";
    subjectSex.value = item?.sex || props.sex || "unknown";
  }
  function togglePrivate() {
    showPrivate.value = !showPrivate.value;
    if (!showPrivate.value) {
      if (existing.value?.isPrivate) resetTarget();
      const selectedRaw = rawItems.value.find(item => item.key === rawId.value);
      if (rawId.value && !selectedRaw) { rawId.value = ""; inputName.value = ""; inputUnit.value = ""; }
    }
  }
  function selectTarget() {
    keywords.value = "";
    sexScope.value = existing.value?.sexScope || "all";
    isPrivate.value = !!existing.value?.isPrivate;
    if (target.value === newTarget) {
      group.value = "";
      name.value = inputName.value;
      units.value = inputUnit.value;
      policy.value = "numeric";
    }
  }
  async function suggest() {
    if (!props.admin || !inputName.value.trim() || !provider.value || !consent.value || suggesting.value) return;
    const request = createScope();
    suggestionRequest = request;
    suggesting.value = true;
    suggestion.value = null;
    error.value = message.value = "";
    try {
      const result = await props.api("/api/standards/suggest", {
        method: "POST", headers: { "Content-Type": "application/json" }, signal: request.signal,
        body: JSON.stringify({ name: inputName.value.trim(), unit: inputUnit.value.trim(), sex: subjectSex.value, provider: provider.value, consent: true }),
      });
      if (request.signal.aborted) return;
      const item = result.code && standards.value.find(row => row.code === result.code);
      if (result.code && !item) throw Error("推荐项目已变更，请重新打开标准库。");
      suggestion.value = {
        code: result.code || "", group: item?.group || result.group,
        name: item?.name || result.name, keyword: result.keyword || inputName.value.trim(),
        sexScope: item?.sexScope || result.sexScope || "all",
        isPrivate: item ? !!item.isPrivate : !!result.isPrivate,
      };
    } catch (failure) {
      if (!request.signal.aborted) error.value = failure.message;
    } finally {
      if (suggestionRequest === request) suggesting.value = false;
    }
  }
  function adoptSuggestion() {
    const candidate = suggestion.value;
    target.value = candidate.code || newTarget;
    selectTarget();
    sexScope.value = candidate.sexScope;
    isPrivate.value = candidate.isPrivate;
    if (!candidate.code) {
      group.value = candidate.group;
      name.value = candidate.name;
    }
    if (candidate.keyword !== inputName.value.trim()) keywords.value = candidate.keyword;
    clearSuggestion();
    message.value = "已填入推荐，请核对归类结果后确认保存。";
  }
  async function save() {
    if (!props.admin || saving.value || !target.value || suggestion.value) return;
    saving.value = true;
    error.value = message.value = "";
    const isNew = target.value === newTarget;
    const body = isNew ? {
      code: "", group: group.value.trim(), name: name.value.trim(),
      units: units.value.trim() ? uniqueEntries(units.value.split(/\r?\n/)) : [""],
      policy: policy.value, keywords: chosenKeywords.value,
    } : { code: target.value, keywords: chosenKeywords.value, removeKeywords: removeKeywords.value };
    if (isNew || sexScope.value !== (existing.value?.sexScope || "all")) body.sexScope = sexScope.value;
    if (isNew || isPrivate.value !== !!existing.value?.isPrivate) body.isPrivate = isPrivate.value;
    try {
      const result = await props.saveStandard(body);
      if (lifetime.signal.aborted) return;
      standards.value = result.standards || [];
      saving.value = false;
      openMode("browse");
      filter.value = groupFilter.value = "";
      message.value = ["已保存到全体成员共用的指标标准库。", result.warning].filter(Boolean).join(" ");
      await load();
    } catch (failure) {
      if (!lifetime.signal.aborted) error.value = failure.message;
    } finally {
      saving.value = false;
    }
  }
  return {
    standards, mode, filter, groupFilter, rawId, inputName, inputUnit,
    provider, consent, suggestion, newTarget, target, group, name,
    units, policy, keywords, sexScope, subjectSex, scopeLabels, removeKeywords, isPrivate, showPrivate, hasPrivate,
    loading, saving, suggesting, batchBusy, message, error, policyLabels,
    groups, visibleGroups, rawItems, existing, chosenKeywords, load, clearSuggestion,
    openMode, selectRaw, selectTarget, togglePrivate, suggest, adoptSuggestion, save
  };
}
