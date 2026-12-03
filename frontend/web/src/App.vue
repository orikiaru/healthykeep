<script setup>
import { useIntakePreview, readingLabel } from "../../client/src/services/intake-preview.js"
import { originalFiles } from "../../client/src/services/report-files-types.js";
import { ref, reactive, computed, nextTick, onMounted, onBeforeUnmount, watch } from "vue";
import {
  saveRemembered,
  loadRemembered,
  clearRememberedPassword,
  saveToken,
  loadToken,
  clearToken,
} from "./remember.js";
import { Capacitor } from "@capacitor/core";
import { prepareReportFile } from "./report-compression.js";
import {readRecord} from "./read-record.js";
import { deviceOrigin, isBasicRequest } from "../../client/src/services/origin.mjs";
import {readRecognition} from "./recognition-stream.js";
import { groupComparisons, formatMetric as val, formatChange, reportColumns } from "../../client/src/pages/archive/report-model.js";
import RecognitionProgress from "./RecognitionProgress.vue";
import ModelKeys from "./ModelKeys.vue";
import PendingImports from "./PendingImports.vue";
import BatchImport from "./BatchImport.vue";
import AnalysisHistory from "./AnalysisHistory.vue";
import ComparisonSummary from "./ComparisonSummary.vue";
import MetricTrend from "./MetricTrend.vue";
import IndicatorStandards from "./IndicatorStandards.vue";
import SourceThumbnail from "./SourceThumbnail.vue";
import SourceViewer from "./SourceViewer.vue";
import { checkedSourceFile, createSourcePreviews, sourceFileTypes, storeReportSource } from "./report-source.js";
import { isImagingPhoto, maxReportFiles, documentRoutes, providersForFiles } from "../../client/src/services/report-files-types.js";
import ModelRoutes from "./ModelRoutes.vue";
const access = ref(""),
  username = ref(""),
  password = ref(""),
  currentPassword = ref(""),
  newPassword = ref(""),
  authMode = ref("login"),
  rememberMode = ref("account"),
  isAdmin = ref(false),
  accounts = ref([]),
  member = ref(""),
  reports = ref([]),
  selected = ref(""),
  report = ref(null),
  providers = ref([]),
  fileRoutes = ref(documentRoutes({})),
  keyProviders = ref([]),
  platformApproved = ref(true),
  status = ref(""),
  view = ref("checking"),
  busy = ref(false),
  editing = ref(null),
  day = ref(""),
  sex = ref("unknown"),
  metrics = ref([]),
  source = ref(""),
  provider = ref(""),
  consent = ref(false),
  reading = ref(false),
  selectedFile = ref(null),
  uploadFile = ref(null),
  fileKind = ref("report");
const { result: intakePreview, error: previewError, loading: previewLoading, preview } = useIntakePreview(day, sex, metrics,
  data => api('/api/reports/preview', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(data) }))
const historyRevision = ref(0), pendingDraftIds = ref([]);
const historyDetail = ref(false);
const historyCount = ref(null), pendingCount = ref(null);
const importConcurrency = ref(1);
function setImportRoutes(archive) {
  providers.value = archive.providers || [];
  fileRoutes.value = documentRoutes(archive);
  keyProviders.value = Array.isArray(archive.keyProviders) ? archive.keyProviders : [...new Set([...providers.value, "DeepSeek", "GPT"])];
  platformApproved.value = archive.platformApproved !== false;
  importConcurrency.value = Number.isSafeInteger(archive.importConcurrency) && archive.importConcurrency > 0 ? archive.importConcurrency : 1;
}
const memoryOptions = { account: "只记账号", both: "记住账号和密码", none: "不保存" };
const reportSources = ref([]), viewingSource = ref(null), removeTarget = ref(null);
const removalDialog = ref(null), sourcePicker = ref(null);
const accountMenu = ref(null), accountOrigin = ref("workspace");
const accountPage = computed(() => ["password", "admin", "keys", "routes"].includes(view.value));
const accountFromStandards = computed(() => accountPage.value && accountOrigin.value === "standards");
const accountReturnLabel = computed(() => accountOrigin.value === "standards" ? "返回指标标准库" : "返回档案");
const keySources = ref({});
function setKeySource(providerName, configured) {
  keySources.value = {...keySources.value, [providerName]: configured ? "个人密钥" : "平台额度"};
}
function providerLabel(name) {
  const label = name === "GPT" ? "ChatGPT" : name;
  return Object.hasOwn(keySources.value, name) ? label + " · " + keySources.value[name] : label;
}
watch(providers, async (routes, previous, onCleanup) => {
  keySources.value = {};
  if (location.protocol !== "https:") return;
  let current = true;
  onCleanup(() => { current = false; });
  const token = access.value;
  await Promise.all(routes.map(async name => {
    try {
      const result = await api("/api/account/model-key?provider=" + encodeURIComponent(name));
      if (current && access.value === token) setKeySource(name, result.configured);
    } catch {
      // Keep the route selectable when its status cannot be loaded.
    }
  }));
});
const sourceById = computed(() => new Map(reportSources.value.map(item => [item.id, item])));
const removalSource = computed(() => sourceById.value.get(removeTarget.value?.sourceId));
const removedSources = reactive(new Set());
const availableSources = computed(() => reportSources.value.filter(item => !removedSources.has(item.id)));
const removalCount = computed(() => {
  const id = removeTarget.value?.sourceId;
  const visible = metrics.value.filter(row => row.sourceId === id).length;
  const previouslyVisible = editing.value?.metrics.filter(row => row.sourceId === id).length || 0;
  const hidden = removedSources.has(id) ? 0 : Math.max(0, (removalSource.value?.metricCount || 0) - previouslyVisible);
  return visible + hidden;
});
const compatibleFiles = computed(() => {
  if (fileKind.value === "imaging") return !selectedFile.value || selectedFile.value.type.startsWith("image/") ? fileRoutes.value.images : [];
  return providersForFiles(fileRoutes.value, selectedFile.value ? [selectedFile.value.type] : []);
});
const inputMode = ref("file");
const sendFile = computed(() => fileKind.value === "imaging" ||
  (inputMode.value === "file" && (selectedFile.value !== null || compatibleFiles.value.length > 0)));
const importProviders = computed(() => sendFile.value ? compatibleFiles.value : providers.value);
function selectInputMode(event) {
  inputMode.value = event.target.value;
  prepareFile(!sendFile.value);
}
async function refreshKeyRoute(name, configured, isGateway = false) {
  if (!isGateway) setKeySource(name, configured);
  await refreshModelRoutes();
}
let routeRefresh = 0;
async function refreshModelRoutes() {
  const version = ++routeRefresh;
  const token = access.value;
  try {
    const archive = await api("/api/archive");
    if (version === routeRefresh && token === access.value) {
      setImportRoutes(archive);
    }
  } catch (failure) {
    if (version === routeRefresh && token === access.value) status.value = failure.message;
  }
}
watch(importProviders, routes => {
  if (!routes.includes(provider.value)) provider.value = routes[0] || "";
}, {flush: "sync"});
watch([provider, sendFile], () => { consent.value = false; }, {flush: "sync"});
const batchFiles = ref([]), batchComponent = ref(null), batchReviewId = ref(0);
const reviewingPending = ref(false);
const appendImport = ref(false);
const awaitingComparison = ref(false);
const comparisonState = ref(null);
const sexLabels = { unknown: "未填写", male: "男", female: "女" };
function reportSex(value) {
  return value === "male" || value === "female" ? value : "unknown";
}
const reportOriginals = computed(() => originalFiles(selectedReport.value?.sources));
const selectedReport = computed(() => reports.value.find(item => String(item.id) === selected.value));
const selectedSex = computed(() => reportSex(selectedReport.value?.sex));
const archiveSources = computed(() => new Map(reports.value.flatMap(report =>
  (report.sources || []).map(source => [source.id, source]))));
const sameDayReport = computed(() => !editing.value && reports.value.find(item => item.day === day.value));
let previews = createSourcePreviews(api), sourcePickerRow = null;
let nextRowKey = 1, nextLocalSourceId = -1;
let generation = 0,
  pending = null;
let archiveNeedsRefresh = false;
async function restoreRemembered() {
  const saved = await loadRemembered();
  rememberMode.value = saved.mode;
  username.value = saved.username;
  password.value = saved.password;
  if (saved.warning) status.value = saved.warning;
}
onMounted(async () => {
  await restoreRemembered();
  const token = await loadToken();
  if (!token) {
    view.value = "login";
    return;
  }
  access.value = token;
  await restoreSession();
});
watch(view, (current, previous) => {
  if ((current === "workspace" && ["analysis-history", "pending-imports"].includes(previous)) ||
      ["analysis-history", "pending-imports"].includes(current)) {
    nextTick(() => window.scrollTo(0, 0));
  }
});
let navigatingBack = false;
let returningHome = false;
const childView = () =>
  Boolean(viewingSource.value) ||
  ["editor", "import", "admin", "password", "keys", "routes", "standards", "analysis-history", "pending-imports"].includes(view.value) ||
  (view.value === "login" && authMode.value === "register");
watch(
  childView,
  (isChild, wasChild) => {
    if (navigatingBack || returningHome) return;
    if (isChild && !history.state?.healthykeepChild) {
      history.pushState({ healthykeepChild: true }, "");
    } else if (wasChild && !isChild && history.state?.healthykeepChild) {
      returningHome = true;
      history.back();
    }
  },
  { flush: "sync" },
);
function openHistoryDetail() {
  historyDetail.value = true;
  history.pushState({ healthykeepChild: true, healthykeepHistoryDetail: true }, "");
}
function closeHistoryDetail() {
  if (history.state?.healthykeepHistoryDetail) history.back();
  else historyDetail.value = false;
}
function onBrowserBack() {
  if (view.value === "analysis-history" && historyDetail.value) {
    historyDetail.value = false;
    return;
  }
  if (returningHome) {
    returningHome = false;
    if (childView()) history.pushState({ healthykeepChild: true }, "");
    return;
  }
  if (!childView()) return;
  if (viewingSource.value || removeTarget.value) {
    navigatingBack = true;
    viewingSource.value = null;
    removeTarget.value = null;
    navigatingBack = false;
    if (childView()) history.pushState({ healthykeepChild: true }, "");
    return;
  }
  if (accountFromStandards.value) {
    leaveAccountPage();
    history.pushState({ healthykeepChild: true }, "");
    return;
  }
  if (busy.value && view.value === "editor") {
    history.pushState({ healthykeepChild: true }, "");
    return;
  }
  if (view.value === "editor" && (batchReviewId.value || reviewingPending.value)) {
    void closeEditor();
    history.pushState({ healthykeepChild: true }, "");
    return;
  }
  if (view.value === "import" && appendImport.value) {
    leaveImport();
    history.pushState({ healthykeepChild: true }, "");
    return;
  }
  navigatingBack = true;
  if (view.value === "import") batchFiles.value = [];
  cancel();
  clearEditor();
  selectedFile.value = null;
  uploadFile.value = null;
  currentPassword.value = "";
  newPassword.value = "";
  editing.value = null;
  if (access.value) {
    returnToWorkspace();
  } else {
    authMode.value = "login";
    view.value = "login";
    password.value = "";
  }
  navigatingBack = false;
}
function closeAccountMenu(restoreFocus = false) {
  const menu = accountMenu.value;
  if (!menu?.open) return;
  menu.open = false;
  if (restoreFocus) menu.querySelector("summary").focus();
}
function dismissOutsideAccountMenu(event) {
  if (!accountMenu.value?.contains(event.target)) closeAccountMenu();
}
onMounted(() => {
  window.addEventListener("popstate", onBrowserBack);
  document.addEventListener("click", dismissOutsideAccountMenu);
  document.addEventListener("focusin", dismissOutsideAccountMenu);
});
onBeforeUnmount(() => {
  window.removeEventListener("popstate", onBrowserBack);
  document.removeEventListener("click", dismissOutsideAccountMenu);
  document.removeEventListener("focusin", dismissOutsideAccountMenu);
  cancel();
  previews.close();
});
const base = import.meta.env.VITE_API_BASE_URL || "";
const fields = [
  ["name", "指标名称", "如：体重"],
  ["value", "原始结果", "如：65.2、<0.1 或阴性"],
  ["unit", "单位", "如：kg"],
  ["reference", "报告参考值", "按报告填写"],
];
const showPrivate = ref(false);
watch([() => selectedReport.value?.id, member, view], () => { showPrivate.value = false; });
const reportHasPrivate = computed(() => report.value ? (report.value.rows || []).some(row => row.isPrivate) : (selectedReport.value?.metrics || []).some(row => row.isPrivate));
const groups = computed(() => {
  const rows = report.value?.rows || [];
  return [...groupComparisons(rows.filter(row => !row.isPrivate)), ...(showPrivate.value ? groupComparisons(rows.filter(row => row.isPrivate)).map(section => ({...section, private:true})) : [])];
});
const today = () => {
  const d = new Date();
  return [
    d.getFullYear(),
    String(d.getMonth() + 1).padStart(2, "0"),
    String(d.getDate()).padStart(2, "0"),
  ].join("-");
};
function endpoint(path) {
  return (base || Capacitor.isNativePlatform() ? deviceOrigin(base) : "") + path;
}
async function api(path, options = {}, responseType = "json") {
  if (isBasicRequest(path) && !options.signal) {
    return readRecord((url, request) => sendRequest(url, request, responseType), path, undefined, options);
  }
  return sendRequest(path, options, responseType);
}
async function sendRequest(path, options, responseType) {
  const token = access.value;
  const res = await fetch(endpoint(path), {
    cache: "no-store",
    ...options,
    headers: { Authorization: "Bearer " + access.value, ...options.headers },
  });
  if (!res.ok) {
    let msg = await res.text();
    try {
      const data = JSON.parse(msg);
      msg = typeof data?.error === "string" ? data.error : (data?.error?.message || msg);
    } catch {}
    if (res.status === 401 && !res.headers.has("X-HealthyKeep-Model-Error") && token && access.value === token && path !== "/api/auth/token") {
      await clearToken();
      clearSession();
      await restoreRemembered();
      status.value = "登录已过期，请重新登录";
      throw Error(status.value);
    }
    const error = Error(msg.trim() || "请求失败");
    error.status = res.status;
    if (res.status === 503 && res.headers.get("X-HealthyKeep-Import-Busy") === "1") {
      error.importRetrySeconds = Math.min(30, Math.max(1, Number(res.headers.get("Retry-After")) || 2));
    }
    throw error;
  }
  if (typeof responseType === "function" && res.headers.get("Content-Type")?.startsWith("text/event-stream"))
    return readRecognition(res, responseType);
  if (responseType === "blob") return res.blob();
  if (res.status === 204) return {};
  const body = await res.text();
  return body ? JSON.parse(body) : {};
}
const reportCache = new Map();
const detailError = ref("");
let reportRequest;
watch(reports, () => { reportCache.clear(); }, {flush:"sync"});
async function show() {
  const v = ++generation;
  const id = selected.value;
  reportRequest?.abort();
  report.value = reportCache.get(id) || null;
  detailError.value = status.value = "";
  if (!id) return;
  const request = reportRequest = new AbortController();
  try {
    const result = await readRecord(api,"/api/report?id=" + encodeURIComponent(id),request.signal);
    if (v === generation) {
      reportCache.set(id,result);
      report.value = result;
    }
  } catch (e) {
    if (v === generation && !request.signal.aborted) detailError.value = e.message;
  }
}
function clearSession() {
  batchFiles.value = [];
  batchReviewId.value = 0;
  reportRequest?.abort();
  detailError.value = "";
  ++generation;
  archiveNeedsRefresh = false;
  cancel();
  clearEditor();
  access.value = "";
  historyCount.value = pendingCount.value = null;
  historyDetail.value = false;
  isAdmin.value = false;
  accounts.value = [];
  member.value = "";
  reports.value = [];
  selected.value = "";
  report.value = null;
  providers.value = [];
  fileRoutes.value = documentRoutes({});
  keyProviders.value = [];
  platformApproved.value = true;
  provider.value = "";
  editing.value = null;
  metrics.value = [];
  day.value = "";
  source.value = "";
  selectedFile.value = null;
  uploadFile.value = null;
  consent.value = false;
  password.value = "";
  currentPassword.value = "";
  newPassword.value = "";
  view.value = "login";
}
async function restoreSession() {
  view.value = "checking";
  try {
    const archive = await api("/api/archive");
    member.value = archive.member;
    isAdmin.value = archive.admin === true;
    reports.value = archive.reports;
    setImportRoutes(archive);
    provider.value = importProviders.value[0] || "";
    selected.value = String(archive.reports[0]?.id || "");
    password.value = "";
    view.value = "workspace";
    await show();
  } catch (e) {
    if (access.value) {
      view.value = "recover";
      status.value = "无法恢复登录状态：" + e.message;
    }
  }
}
async function login() {
  busy.value = true;
  status.value = "";
  try {
    const credentials = {
      username: username.value.trim(),
      password: password.value,
    };
    if (authMode.value === "register") {
      await api("/api/auth/register", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(credentials),
      });
      password.value = "";
      authMode.value = "login";
      status.value = "注册申请已提交，请等待管理员审批后登录。";
      return;
    }
    const session = await api("/api/auth/token", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(credentials),
    });
    access.value = session.token;
    isAdmin.value = session.admin === true;
    password.value = "";
    const a = await api("/api/archive");
    member.value = a.member;
    isAdmin.value = a.admin === true;
    reports.value = a.reports;
    setImportRoutes(a);
    provider.value = importProviders.value[0] || "";
    selected.value = String(a.reports[0]?.id || "");
    const warning = await saveRemembered(
      rememberMode.value,
      credentials.username,
      credentials.password,
    );
    const tokenWarning = await saveToken(access.value);
    view.value = "workspace";
    await show();
    if (warning || tokenWarning)
      status.value = [warning, tokenWarning].filter(Boolean).join(" ");
  } catch (e) {
    if (access.value) clearSession();
    status.value = e.message;
  } finally {
    busy.value = false;
  }
}
async function logout() {
  busy.value = true;
  let warning = "";
  try {
    await api("/api/auth/token", { method: "DELETE" });
  } catch (e) {
    warning = "退出时未能确认令牌撤销：" + e.message;
  } finally {
    const removed = await clearToken();
    clearSession();
    await restoreRemembered();
    if (!removed && !warning)
      warning = "无法清除本地登录状态，请关闭并清理浏览器站点数据。";
    busy.value = false;
    if (warning) status.value = warning;
  }
}
async function changePassword() {
  busy.value = true;
  try {
    await api("/api/auth/password", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        currentPassword: currentPassword.value,
        newPassword: newPassword.value,
      }),
    });
    await clearRememberedPassword(username.value.trim());
    await clearToken();
    clearSession();
    rememberMode.value =
      rememberMode.value === "both" ? "account" : rememberMode.value;
    status.value = "密码已修改，请重新登录。";
  } catch (e) {
    status.value = e.message;
  } finally {
    busy.value = false;
  }
}
async function openAccountPage(page) {
  if ((page === "routes" || page === "admin") && !isAdmin.value) return;
  accountOrigin.value = view.value;
  closeAccountMenu();
  ++generation;
  status.value = "";
  view.value = page;
  if (page !== "admin") return;
  accounts.value = [];
  busy.value = true;
  try {
    const result = await api("/api/admin/accounts");
    if (view.value === "admin") accounts.value = result.accounts;
  } catch (e) {
    if (view.value === "admin") status.value = e.message;
  } finally {
    busy.value = false;
  }
}
function leaveAccountPage() {
  currentPassword.value = "";
  newPassword.value = "";
  status.value = "";
  if (accountOrigin.value === "standards") openStandards();
  else returnToWorkspace();
}
const ruleSource = ref(null);
function configureRule(item) {
  const current = item.current?.code?.startsWith("raw/");
  const metric = current ? item.current : item.previous;
  const day = current ? report.value.day : report.value.previousDay;
  const source = reports.value.find(entry => entry.day === day &&
    entry.metrics?.some(row => row.code === metric.code && row.unit === metric.unit));
  openStandards({ name: metric.name, unit: metric.unit || "", sex: source?.sex || "unknown" });
}
function openStandards(source = null) {
  ++generation;
  ruleSource.value = source;
  status.value = "";
  view.value = "standards";
}
async function refreshStandardArchive() {
  const token = access.value;
  const archive = await api("/api/archive");
  if (access.value !== token) return;
  reports.value = archive.reports;
  if (!reports.value.some((item) => String(item.id) === selected.value))
    selected.value = String(reports.value[0]?.id || "");
  archiveNeedsRefresh = false;
  if (view.value === "workspace") await show();
}
async function returnToWorkspace() {
  view.value = "workspace";
  if (!archiveNeedsRefresh) return show();
  try {
    await refreshStandardArchive();
  } catch (e) {
    if (access.value) status.value = "档案刷新失败：" + e.message;
  }
}
async function saveStandard(body, {deferRefresh = false, flush = false} = {}) {
  if (!isAdmin.value) throw Error("仅管理员可以修改指标标准库。");
  const token = access.value;
  let result = {};
  if (!flush) {
    result = await api("/api/admin/standards", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
    });
    if (access.value !== token) throw Error("登录状态已改变。");
    archiveNeedsRefresh = true;
  }
  if (deferRefresh || !archiveNeedsRefresh) return result;
  try {
    await refreshStandardArchive();
  } catch (e) {
    return { ...result, warning: "档案刷新失败，返回档案时将重试。" };
  }
  return result;
}
async function review(id, decision) {
  busy.value = true;
  try {
    await api("/api/admin/review", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ id, status: decision }),
    });
    const result = await api("/api/admin/accounts");
    accounts.value = result.accounts;
  } catch (e) {
    status.value = e.message;
  } finally {
    busy.value = false;
  }
}
function metricRow(x = {}, sourceId = 0) {
  return {
    key: nextRowKey++, sourceId, sourcePage: Number(x.sourcePage || 0),
    name: x.name || "",
    value: x.value || "",
    unit: x.unit || "",
    reference: x.reference || "",
  };
}
function clearEditor() {
  reviewingPending.value = false;
  pendingDraftIds.value = [];
  removedSources.clear();
  previews.close();
  previews = createSourcePreviews(api);
  viewingSource.value = null;
  removeTarget.value = null;
  sourcePickerRow = null;
  reportSources.value = [];
  metrics.value = [];
  editing.value = null;
  appendImport.value = false;
}
function openEditor(item = null) {
  ++generation;
  clearEditor();
  editing.value = item;
  day.value = item?.day || today();
  sex.value = reportSex(item?.sex);
  reportSources.value = (item?.sources || []).map(s => ({ ...s, id: Number(s.id) }));
  metrics.value = item
    ? item.metrics.map(x => metricRow(x, Number(x.sourceId || 0)))
    : [metricRow()];
  view.value = "editor";
  status.value = "";
}
function resumeDraft(source, draft) {
  const fromPending = view.value === "pending-imports";
  openEditor();
  reviewingPending.value = fromPending;
  day.value = draft.day || today();
  sex.value = reportSex(draft.sex);
  reportSources.value = [source];
  pendingDraftIds.value = [source.id];
  metrics.value = draft.metrics.map(row => metricRow(row, source.id));
  void preview();
  status.value = "请对照原件核对指标，确认保存后纳入正式报告。";
}
async function closeEditor() {
  const destination = batchReviewId.value ? "import" : reviewingPending.value ? "pending-imports" : "workspace";
  batchReviewId.value = 0;
  clearEditor();
  status.value = "";
  view.value = destination;
  if (destination === "workspace") await show();
}
function resumeBatchDraft(source, draft) {
  resumeDraft(source, draft);
  batchReviewId.value = source.id;
}
function resolveBatchDraft() {
  if (batchReviewId.value) batchComponent.value?.resolve(batchReviewId.value);
}
async function discardPendingForm() {
  if (busy.value || !pendingDraftIds.value.length) return;
  const sourceIds = [...new Set(pendingDraftIds.value)];
  const files = reportSources.value.filter(item => sourceIds.includes(item.id)).map(item => item.name);
  if (!window.confirm("删除整份待确认表单？\n" + files.join("\n") + "\n重新登录后也不会再提示核对。已保存的报告和它们引用的原件会保留。")) return;
  const token = access.value;
  busy.value = true;
  try {
    await api("/api/import/pending", {
      method: "DELETE",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ sourceIds }),
    });
    if (access.value !== token) return;
    resolveBatchDraft();
    await closeEditor();
    if (access.value === token && !status.value) status.value = "已删除待确认表单。";
  } catch (error) {
    if (access.value === token) status.value = error.message;
  } finally {
    busy.value = false;
  }
}
function registerLocalFile(file) {
  const item = { id: nextLocalSourceId--, name: file.name, mimeType: file.type, file };
  reportSources.value.push(item);
  return item.id;
}
function pickSource(row) {
  sourcePickerRow = row;
  sourcePicker.value.click();
}
function attachFile(event) {
  const file = event.target.files[0];
  event.target.value = "";
  if (!file || !sourcePickerRow) return;
  try {
    sourcePickerRow.sourcePage = 0;
    sourcePickerRow.sourceId = registerLocalFile(checkedSourceFile(file));
    status.value = "";
  } catch (e) {
    status.value = e.message;
  } finally {
    sourcePickerRow = null;
  }
}
async function askRemove(row) {
  removeTarget.value = row;
  await nextTick();
  removalDialog.value?.showModal();
}
function removeMetrics(allFromFile) {
  const row = removeTarget.value;
  if (!row || (allFromFile && !removalSource.value)) return;
  if (allFromFile && row.sourceId > 0) removedSources.add(row.sourceId);
  metrics.value = allFromFile
    ? metrics.value.filter(item => item.sourceId !== row.sourceId)
    : metrics.value.filter(item => item.key !== row.key);
  removeTarget.value = null;
  status.value = "已从草稿移除，保存后生效。";
}
async function save() {
  if (busy.value) return;
  const rows = metrics.value.filter(row => row.name.trim());
  if (!editing.value && !rows.length) {
    status.value = "请先填写至少一项指标的名称。";
    return;
  }
  busy.value = true;
  const token = access.value;
  const staged = new Set();
  const uploadController = new AbortController();
  pending = uploadController;
  const savedDay = day.value;
  const isEdit = Boolean(editing.value);
  let savedMessage = "";
  try {
    const ids = new Map();
    for (const id of new Set(rows.map(row => row.sourceId))) {
      if (id >= 0) continue;
      const item = sourceById.value.get(id);
      status.value = "正在保存来源文件：" + item.name;
      const source = await storeReportSource(api, item.file, uploadController.signal, () => {
        if (access.value !== token) throw Error("登录状态已改变。");
      });
      staged.add(source.id);
      ids.set(id, source.id);
    }
    if (access.value !== token) throw Error("登录状态已改变。");
    status.value = "正在保存报告…";
    const result = await api(
      editing.value
        ? "/api/reports?id=" + encodeURIComponent(editing.value.id)
        : "/api/reports",
      {
        method: editing.value ? "PUT" : "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({
          day: savedDay,
          sex: sex.value,
          metrics: rows.map(x => ({
            name: x.name.trim(), value: x.value.trim(), unit: x.unit.trim(), reference: x.reference.trim(),
            sourceId: ids.get(x.sourceId) ?? x.sourceId, sourcePage: x.sourcePage,
          })),
          revision: editing.value?.revision,
          removeSourceIds: [...removedSources],
          visibilityVersion: editing.value?.visibilityVersion,
          ...(pendingDraftIds.value.length ? {confirmDraftIds:pendingDraftIds.value} : {}),
        }),
      },
    );
    resolveBatchDraft();
    savedMessage = "报告已保存。";
    if (!isEdit) {
      savedMessage = result.added > 0 || result.updated > 0
        ? "新增 " + result.added + " 项，补全 " + result.updated + " 项，忽略 " + result.ignored + " 项重复指标。"
        : "报告无变化，忽略 " + result.ignored + " 项重复指标。";
    }
    if (access.value !== token) return;
    status.value = "报告已保存，正在刷新档案…";
    const knownId = editing.value?.id || reports.value.find(r => r.day === savedDay)?.id;
    const refresh = new AbortController();
    const readDetail = id => readRecord(api,"/api/report?id=" + encodeURIComponent(id),refresh.signal)
      .then(value => ({value}), error => ({error}));
    // A new date gets its report ID from the refreshed archive.
    const detail = knownId ? readDetail(knownId) : null;
    try {
      const archive = await readRecord(api,"/api/archive",refresh.signal);
      if (access.value !== token) return;
      reports.value = archive.reports;
      const savedReport = archive.reports.find(r => r.day === savedDay);
      selected.value = String(savedReport?.id || archive.reports[0]?.id || "");
      const returnToBatch = Boolean(batchReviewId.value);
      batchReviewId.value = 0;
      clearEditor();
      detailError.value = "";
      report.value = null;
      view.value = returnToBatch ? "import" : "workspace";
      const version = ++generation;
      status.value = savedMessage;
      if (selected.value) {
        const response = await (detail && String(knownId) === selected.value ? detail : readDetail(selected.value));
        if (version === generation && access.value === token && view.value === "workspace") {
          if (response.error) detailError.value = response.error.message;
          else {
            reportCache.set(selected.value,response.value);
            report.value = response.value;
          }
        }
      }
    } finally { refresh.abort(); }
  } catch (e) {
    if (access.value !== token) return;
    if (savedMessage) {
      const returnToBatch = Boolean(batchReviewId.value);
      batchReviewId.value = 0;
      clearEditor();
      view.value = returnToBatch ? "import" : "workspace";
      archiveNeedsRefresh = true;
      status.value = savedMessage + " 刷新档案后可查看。";
    } else {
      const cleanup = await Promise.allSettled([...staged].map(id =>
        api("/api/report/source?id=" + id, { method: "DELETE" })));
      if (access.value === token) status.value = e.message + (cleanup.some(r => r.status === "rejected") ? " 部分暂存来源清理未确认。" : "");
    }
  } finally {
    if (pending === uploadController) pending = null;
    busy.value = false;
  }
}
function cancel() {
  awaitingComparison.value = false;
  pending?.abort();
  pending = null;
  reading.value = false;
}
function openImport(append = false) {
  batchFiles.value = [];
  cancel();
  if (!append) clearEditor();
  else {
    previews.close();
    previews = createSourcePreviews(api);
  }
  appendImport.value = append;
  source.value = "";
  selectedFile.value = null;
  uploadFile.value = null;
  fileKind.value = "report";
  inputMode.value = "file";
  consent.value = false;
  view.value = "import";
  status.value = "";
  ++generation;
}
function leaveImport() {
  batchFiles.value = [];
  batchReviewId.value = 0;
  cancel();
  source.value = "";
  selectedFile.value = null;
  uploadFile.value = null;
  consent.value = false;
  if (!appendImport.value) return closeEditor();
  appendImport.value = false;
  view.value = "editor";
  status.value = "";
}
function fileSize(bytes) {
  return (bytes / 1024).toFixed(1) + " KB";
}
function previewFile(file) {
  viewingSource.value = {name: file.name, mimeType: file.type, file};
}
async function prepareFile(readText = false, reviewPdf = false) {
  cancel();
  const file = selectedFile.value;
  const preparedFile = reviewPdf ? uploadFile.value : null;
  uploadFile.value = null;
  consent.value = false;
  if (!file) return;
  if (fileKind.value === "imaging" && !file.type.startsWith("image/")) {
    status.value = "CT / 核磁请单独选择图片；PDF 请选择常规报告。";
    return;
  }
  const c = (pending = new AbortController());
  reading.value = true;
  status.value = "正在准备文件" + (readText ? "并读取文字…" : "…");
  try {
    const originalPdf = file.type === "application/pdf" && sendFile.value;
    const textTask = readText && (!originalPdf || reviewPdf)
      ? import("./file-reader.js").then(({ readFile }) =>
          readFile(file, c.signal, (message) => {
            if (!c.signal.aborted) status.value = message;
          }),
        )
      : Promise.resolve(source.value);
    const [prepared, textResult] = await Promise.allSettled([
      preparedFile || prepareReportFile(file, {
        preserveDetail: fileKind.value === "imaging",
        signal: c.signal,
      }),
      textTask,
    ]);
    if (c.signal.aborted) return;
    if (prepared.status === "rejected") throw prepared.reason;
    uploadFile.value = prepared.value;
    if (textResult.status === "fulfilled") source.value = textResult.value;
    else if (readText) source.value = "";
    status.value =
      textResult.status === "rejected"
        ? "本机文字读取失败，可以手动粘贴报告文字，或选择支持文件的模型。"
        : "请核对文字和文件，再选择模型并确认发送。";
  } catch (e) {
    if (!c.signal.aborted) status.value = e.message;
  } finally {
    if (pending === c) reading.value = false;
  }
}
async function read(event, appendSelection = false) {
  const files = Array.from(event.target.files);
  if (!files.length) return;
  if (appendSelection && selectedFile.value) files.unshift(selectedFile.value);
  if (files.length > 1) {
    try {
      if (files.length > maxReportFiles) throw Error("每批最多添加 " + maxReportFiles + " 份文件。");
      const checked = files.map(checkedSourceFile);
      cancel();
      batchFiles.value = checked.map((file, index) => ({ file, imaging: appendSelection && index === 0 ? fileKind.value === "imaging" : isImagingPhoto(file) }));
      selectedFile.value = uploadFile.value = null;
      source.value = "";
      consent.value = false;
      status.value = "";
    } catch (error) {
      event.target.value = "";
      status.value = error.message;
    }
    return;
  }
  cancel();
  try {
    const file = files[0];
    source.value = "";
    selectedFile.value = file ? checkedSourceFile(file) : null;
  } catch (e) {
    event.target.value = "";
    selectedFile.value = null;
    uploadFile.value = null;
    source.value = "";
    consent.value = false;
    status.value = e.message;
    return;
  }
  source.value = "";
  fileKind.value = isImagingPhoto(selectedFile.value) ? "imaging" : "report";
  await prepareFile(true);
}
async function recognize() {
  const file = uploadFile.value;
  const original = selectedFile.value;
  if (!importProviders.value.includes(provider.value)) {
    status.value = "尚未配置支持文件识别的模型线路。";
    return;
  }
  if (sendFile.value && (!file || !original)) {
    status.value = "请选择报告文件。";
    return;
  }
  if (sendFile.value && file.size > 8 * 1024 * 1024) {
    status.value = "发送文件超过 8 MB，请缩小后重试。";
    return;
  }
  cancel();
  const c = (pending = new AbortController());
  reading.value = true;
  status.value = "";
  try {
    const selection = {provider: provider.value, consent: consent.value};
    let path = "/api/import/draft";
    let body, contentType;
    if (sendFile.value) {
      path += "?" + new URLSearchParams(selection);
      body = file;
      contentType = file.type || "application/octet-stream";
    } else {
      const text = source.value.trim();
      if (!text || Array.from(text).length > 30000) throw Error("请提供 1 至 30000 字的报告文字。");
      body = JSON.stringify({...selection, text});
      contentType = "application/json";
    }
    let storedSource;
    if (original) {
      status.value = "正在保存报告原件…";
      storedSource = await storeReportSource(api, original, c.signal);
      c.signal.throwIfAborted();
      path += (path.includes("?") ? "&" : "?") + "id=" + storedSource.id;
      if (sendFile.value && file === original) body = undefined;
      status.value = "";
    }
    comparisonState.value = null;
    awaitingComparison.value = true;
    const draft = await api(path, {
      method: "POST", headers: {"Content-Type": contentType, Accept: "text/event-stream"}, body, signal: c.signal,
    }, state => {
      if (!c.signal.aborted) comparisonState.value = {...state, received: performance.now()};
    });
    if (c.signal.aborted) return;
    if (!draft.metrics?.length) throw Error("文件中未识别到指标，可返回手动录入。");
    const importedSex = reportSex(draft.sex);
    if (appendImport.value && sex.value !== "unknown" && importedSex !== "unknown" && sex.value !== importedSex)
      throw Error("文件识别的体检人性别（" + sexLabels[importedSex] + "）与当前报告（" + sexLabels[sex.value] + "）不一致。请核对体检人，返回编辑或更换文件。");
    const prior = appendImport.value
      ? metrics.value.filter(row => row.sourceId || fields.some(([key]) => row[key].trim()))
      : [];
    if (prior.length + draft.metrics.length > 250) throw Error("合并后超过 250 项，请缩小本次识别范围。");
    if (!appendImport.value) {
      openEditor();
      day.value = draft.day || today();
    }
    if (sex.value === "unknown") sex.value = importedSex;
    const id = storedSource?.id || 0;
    if (storedSource) {
      pendingDraftIds.value.push(id);
      reportSources.value.push(storedSource);
    }
    metrics.value = [...prior, ...draft.metrics.map(row => metricRow(row, id))];
    if (!editing.value) void preview();
    selectedFile.value = null;
    uploadFile.value = null;
    source.value = "";
    appendImport.value = false;
    view.value = "editor";
    status.value =
      "已完成 " + draft.attempts + " 次识别，请对照原件核对后保存。";
  } catch (e) {
    if (!c.signal.aborted) status.value = e.message;
  } finally {
    if (pending === c) {
      reading.value = false;
      awaitingComparison.value = false;
    }
  }
}
async function remove() {
  const r = reports.value.find((x) => String(x.id) === String(selected.value));
  if (!r || !confirm("确定删除 " + r.day + " 的体检报告及其全部指标？")) return;
  busy.value = true;
  try {
    await api("/api/reports?id=" + encodeURIComponent(r.id), {
      method: "DELETE",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ revision: r.revision }),
    });
    reports.value = reports.value.filter((x) => x.id !== r.id);
    selected.value = String(reports.value[0]?.id || "");
    await show();
  } catch (e) {
    status.value = e.message;
  } finally {
    busy.value = false;
  }
}
function printReport() {
  window.print();
}
</script>
<template>
  <header>
    <b class="brand"><span>✚</span> HealthyKeep</b><span>家庭体检档案</span>
    <a v-if="view === 'login' && !Capacitor.isNativePlatform()" class="mobile-entry" href="/mobile/">返回体检档案</a>
  </header>
  <main>
    <p v-if="view === 'checking'" role="status">正在检查登录状态…</p>
    <section v-if="view === 'recover'" class="admin-panel">
      <h1>暂时无法恢复登录</h1>
      <button @click="restoreSession">重试</button>
      <button class="quiet" @click="logout">退出</button>
    </section>
    <form v-if="view === 'login'" @submit.prevent="login">
      <h1>{{ authMode === "login" ? "登录家庭档案" : "注册账号" }}</h1>
      <label
        >账号<input v-model="username" required autocomplete="username"
      /></label>
      <label
        >密码<input
          v-model="password"
          type="password"
          required
          :autocomplete="
            authMode === 'login' ? 'current-password' : 'new-password'
          "
      /></label>
      <p v-if="authMode === 'register'">注册后请等待管理员审批；获批后可使用档案和个人密钥，公共额度由管理员决定。</p>
      <details v-if="authMode === 'login'" class="login-memory">
        <summary>本机登录偏好<span>{{ memoryOptions[rememberMode] }}</span></summary>
        <div role="radiogroup" aria-label="本机登录偏好">
          <label v-for="(label, value) in memoryOptions" :key="value">
            <input v-model="rememberMode" type="radio" name="remember-mode" :value="value" />{{ label }}
          </label>
        </div>
      </details>
      <button :disabled="busy">
        {{ authMode === "login" ? "登录" : "提交注册" }}
      </button>
      <button
        type="button"
        class="quiet"
        :disabled="busy"
        @click="
          authMode = authMode === 'login' ? 'register' : 'login';
          status = '';
        "
      >
        {{ authMode === "login" ? "注册账号" : "返回登录" }}
      </button>
    </form>
    <section v-if="view === 'routes' && isAdmin">
      <button type="button" class="quiet back" @click="leaveAccountPage">← {{ accountReturnLabel }}</button>
      <ModelRoutes :api="api" @change="refreshModelRoutes" />
    </section>
    <section v-if="view === 'keys'">
      <button type="button" class="quiet back" @click="leaveAccountPage">← {{ accountReturnLabel }}</button>
      <ModelKeys :providers="keyProviders" :admin="isAdmin" :platform-approved="platformApproved" :api="api" @change="refreshKeyRoute" />
    </section>
    <form v-if="view === 'password'" @submit.prevent="changePassword">
      <button
        type="button"
        class="quiet back"
        :disabled="busy"
        @click="leaveAccountPage"
      >
        ← {{ accountReturnLabel }}
      </button>
      <h1>修改密码</h1>
      <label
        >当前密码<input
          v-model="currentPassword"
          type="password"
          autocomplete="current-password"
          required
      /></label>
      <label
        >新密码<input
          v-model="newPassword"
          type="password"
          autocomplete="new-password"
          required
      /></label>
      <button :disabled="busy">保存新密码</button
      ><button
        type="button"
        class="quiet"
        :disabled="busy"
        @click="leaveAccountPage"
      >
        取消
      </button>
    </form>
    <section v-if="view === 'admin'" class="admin-panel">
      <button type="button" class="quiet back" :disabled="busy" @click="leaveAccountPage">
        ← {{ accountReturnLabel }}
      </button>
      <h1>账号审核</h1>
      <p>批准可使用公共额度；仅开通服务可登录、管理档案和个人密钥，不使用公共额度；停用后不能登录。</p>
      <p v-if="!accounts.length && !status">{{ busy ? "正在读取账号…" : "暂无账号。" }}</p>
      <div v-for="account in accounts" :key="account.id" class="admin-row">
        <span
          >{{ account.username }} ·
          {{
            account.status === "pending"
              ? "待审批"
              : account.status === "approved"
                ? "已批准"
                : account.status === "service_only"
                  ? "仅服务"
                  : account.status === "rejected"
                  ? "已停用"
                  : account.status
          }}</span
        >
        <div v-if="!account.admin">
          <button v-if="account.status !== 'approved'" :disabled="busy" @click="review(account.id, 'approved')">
            批准
          </button>
          <button v-if="account.status !== 'service_only'" class="quiet" :disabled="busy" @click="review(account.id, 'service_only')">仅开通服务</button>
          <button
            v-if="account.status !== 'rejected'"
            class="quiet"
            :disabled="busy"
            @click="review(account.id, 'rejected')"
          >
            停用
          </button>
        </div>
      </div>
      <button class="quiet" :disabled="busy" @click="leaveAccountPage">{{ accountReturnLabel }}</button>
    </section>
    <nav v-if="view === 'workspace' || view === 'standards'" class="workspace-sections" aria-label="工作台">
      <div class="workspace-tabs">
        <button type="button" :aria-current="view === 'workspace' ? 'page' : undefined"
          @click="view !== 'workspace' && returnToWorkspace()">体检档案</button>
        <button type="button" :aria-current="view === 'standards' ? 'page' : undefined"
          @click="view !== 'standards' && openStandards()">指标标准库</button>
      </div>
      <details ref="accountMenu" class="account-menu" @keydown.esc.prevent="closeAccountMenu(true)">
        <summary :title="member + ' · 账号与设置'">
          <span class="account-name">{{ member }}</span>
          <span>· {{ isAdmin ? "管理员" : "普通用户" }}</span>
        </summary>
        <div class="account-actions">
          <a v-if="!Capacitor.isNativePlatform()" class="quiet" href="/mobile/">返回体检档案</a>
          <button type="button" class="quiet" :disabled="busy" @click="openAccountPage('password')">修改密码</button>
          <button type="button" class="quiet" :disabled="busy" @click="openAccountPage('keys')">个人模型密钥</button>
          <button v-if="isAdmin" type="button" class="quiet" :disabled="busy" @click="openAccountPage('routes')">模型线路</button>
          <button v-if="isAdmin" type="button" class="quiet" :disabled="busy" @click="openAccountPage('admin')">账号审核</button>
          <button type="button" class="quiet" :disabled="busy" @click="closeAccountMenu(); logout()">退出</button>
        </div>
      </details>
    </nav>
    <div v-if="view === 'workspace' && !platformApproved" class="subpanel">公共模型额度未开通，仍可管理档案并使用个人模型密钥。 <button type="button" class="quiet" @click="openAccountPage('keys')">配置个人模型密钥</button></div>
    <IndicatorStandards v-if="view === 'standards' || accountFromStandards" v-show="view === 'standards'" :admin="isAdmin" :active="view === 'standards'" :reports="reports"
      :providers="providers" :provider-label="providerLabel" :sex="selectedSex" :rule-source="ruleSource" :api="api" :save-standard="saveStandard" />
    <div v-if="view === 'workspace'" id="workspace">
      <nav class="workspace-toolbar">
        <div class="toolbar-top">
          <label
            >体检日期
            <select v-model="selected" @change="show">
              <option v-for="r in reports" :key="r.id" :value="String(r.id)">
                {{ r.day }}
              </option>
            </select></label
          >
        </div>
        <div class="toolbar-actions">
          <button @click="openImport()">照片 / PDF 识别录入</button
          ><button class="quiet" @click="openEditor()">手动录入</button
          ><button
            class="quiet"
            :disabled="!selected"
            @click="openEditor(reports.find((r) => String(r.id) === selected))"
          >
            编辑报告</button
          ><button class="quiet" :disabled="!selected || busy" @click="remove">
            删除报告</button
          ><button
            class="quiet"
            :disabled="!report"
            @click="printReport"
          >
            打印报告
          </button>
        </div>
      </nav>
      <nav class="archive-links" aria-label="档案记录">
        <button type="button" class="quiet" @click="view = 'analysis-history'">查看历史记录<span v-if="historyCount">（{{ historyCount }}）</span></button>
        <button type="button" class="quiet" @click="view = 'pending-imports'">核对未确认表单<span v-if="pendingCount">（{{ pendingCount }}）</span></button>
      </nav>
      <article>
        <div class="mast">
          <small>HEALTH EXAMINATION REPORT</small>
          <h1>健康体检报告</h1>
          <div id="metadata">
            {{ member }}
            <template v-if="selectedReport"
              >｜ {{ selectedReport.day }} ｜ 体检人性别：{{ sexLabels[selectedSex] }}
              <template v-if="report?.previousDay"
                >｜ 对照日期 {{ report.previousDay }}</template
              ></template
            >
          </div>
        </div>
        <details v-if="reportOriginals.length" class="report-files">
          <summary>本次报告的导入原件（{{ reportOriginals.length }} 份）</summary>
          <button v-for="source in reportOriginals" :key="source.id" type="button" class="quiet"
            @click="viewingSource = source">{{ source.name }} · 查看与下载</button>
        </details>
        <div v-if="!selected">还没有体检记录。</div>
        <p v-if="selected && detailError" role="alert">报告详情刷新失败：{{ detailError }} <button type="button" class="quiet" @click="show">重试</button></p>
        <button v-if="reportHasPrivate" type="button" class="quiet" :aria-expanded="showPrivate" @click="showPrivate = !showPrivate">{{ showPrivate ? "收起隐私标签" : "展开隐私标签" }}</button>
        <template v-if="selectedReport && !report">
          <p v-if="!detailError" role="status">正在读取对比结果…</p>
          <table v-if="selectedReport.metrics?.length" aria-label="本次报告原值">
            <thead><tr><th>项目</th><th>本次结果</th><th>参考值</th></tr></thead>
            <tbody><tr v-for="(metric,i) in selectedReport.metrics.filter(item => showPrivate || !item.isPrivate)" :key="i">
              <td>{{ metric.name }}</td><td>{{ val(metric) }}</td><td>{{ metric.reference || "—" }}</td>
            </tr></tbody>
          </table>
        </template>
        <template v-for="{ name, rows, private: isPrivateSection } in groups" :key="(isPrivateSection ? 'private-' : 'public-') + name"
          ><h2>{{ isPrivateSection ? "隐私标签 · " : "" }}【{{ name }}】</h2>
          <table>
            <thead>
              <tr>
                <th v-for="h in reportColumns" :key="h">
                  {{ h }}
                </th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="(item, i) in rows" :key="i">
                <td>
                  {{ item.name
                  }}<small
                    v-if="item.current && item.current.name !== item.name"
                    >{{ item.current.name }}</small
                  >
                </td>
                <td :class="{ flag: item.flag }">
                  {{ val(item.current) }} {{ item.flag }}
                  <button v-if="archiveSources.has(item.current?.sourceId)" type="button" class="quiet"
                    @click="viewingSource = {...archiveSources.get(item.current.sourceId), sourcePage:item.current.sourcePage}">查看本次{{ item.current.sourcePage ? "第 " + item.current.sourcePage + " 页" : "原件" }}</button>
                </td>
                <td>{{ val(item.previous) }}
                  <button v-if="archiveSources.has(item.previous?.sourceId)" type="button" class="quiet"
                    @click="viewingSource = {...archiveSources.get(item.previous.sourceId), sourcePage:item.previous.sourcePage}">查看上次{{ item.previous.sourcePage ? "第 " + item.previous.sourcePage + " 页" : "原件" }}</button>
                </td>
                <td>
                  {{ formatChange(item) }}
                  <MetricTrend @analyzed="historyRevision++"
                    :reports="reports"
                    :row="item"
                    :day="report.day"
                    :providers="providers" :provider-label="providerLabel"
                    :api="api"
                  />
                  <button v-if="isAdmin && (item.current?.code?.startsWith('raw/') || item.previous?.code?.startsWith('raw/'))"
                    type="button" class="quiet" @click="configureRule(item)">设置项目规则</button>
                </td>
                <td>{{ item.current?.reference || "—" }}</td>
              </tr>
            </tbody></table
        ></template>
      </article>
      <ComparisonSummary v-if="reports.length >= 2 && providers.length" :reports="reports" :providers="providers"
        :provider-label="providerLabel" :api="api" @generated="historyRevision++" />
    </div>
    <PendingImports v-if="view === 'workspace' || view === 'pending-imports'" v-show="view === 'pending-imports'" :active="view === 'pending-imports'" :api="api"
      @count="pendingCount = $event" @back="returnToWorkspace" @resume="resumeDraft" />
    <AnalysisHistory v-if="view === 'workspace' || view === 'analysis-history'" v-show="view === 'analysis-history'" :active="view === 'analysis-history'"
      :api="api" :revision="historyRevision" :detail="historyDetail" @count="historyCount = $event" @back="returnToWorkspace"
      @open-detail="openHistoryDetail" @back-detail="closeHistoryDetail" />
    <form v-if="view === 'editor'" id="editor" :inert="busy" @submit.prevent="save">
      <button
        type="button"
        class="quiet back"
        :disabled="busy"
        @click="closeEditor"
      >
        ← {{ batchReviewId ? "返回批量导入" : reviewingPending ? "返回待确认表单" : "返回档案" }}
      </button>
      <h1>{{ editing ? "编辑体检报告" : "录入体检报告" }}</h1>
      <label
        >体检日期<input v-model="day" type="date" :max="today()" required
      /></label>
      <label>体检人性别
        <select v-model="sex">
          <option v-for="(label, value) in sexLabels" :key="value" :value="value">{{ label }}</option>
        </select>
      </label>
      <p v-if="!editing"><template v-if="sameDayReport">当天已有报告（体检人性别：{{ sexLabels[reportSex(sameDayReport.sex)] }}）。</template>只填指标名称也可以保存。同日同名指标可补全空字段，相同内容会忽略，两边都填了但值不同时会提示冲突。</p>
      <div v-if="!editing">
        <button type="button" :disabled="busy || previewLoading" @click="preview">预览同日补录</button>
        <div v-if="previewError">{{ previewError }}</div>
        <div v-if="intakePreview">
          新增 {{ intakePreview.added }} 项 · 补全 {{ intakePreview.updated }} 项 · 重复 {{ intakePreview.ignored }} 项 · 待核对 {{ intakePreview.conflicts.length }} 项
          <div v-for="(item, index) in intakePreview.conflicts" :key="index" class="intake-conflict">
            <div>{{ item.reason }}</div>
            <div class="intake-readings">
              <div>已有：{{ readingLabel(item.saved) }}</div>
              <div>本次：{{ readingLabel(item.incoming) }}</div>
            </div>
          </div>
        </div>
      </div>
      <input ref="sourcePicker" type="file" hidden :accept="sourceFileTypes" @change="attachFile" />
      <fieldset v-for="(metric, i) in metrics" :key="metric.key">
        <legend>指标 {{ i + 1 }}</legend>
        <label v-for="[key, title, hint] in fields" :key="key"
          >{{ title
          }}<input
            v-model="metric[key]"
            :placeholder="hint"
            maxlength="80"
          /></label
        >
        <div class="metric-source">
          <label>指标来源
            <select v-model="metric.sourceId" @change="metric.sourcePage = 0" aria-label="指标来源">
              <option :value="0">手动录入（无附件）</option>
              <option v-for="item in availableSources" :key="item.id" :value="item.id">{{ item.name }}</option>
            </select>
          </label>
          <SourceThumbnail v-if="sourceById.has(metric.sourceId)" :key="metric.sourceId"
            :source="sourceById.get(metric.sourceId)" :thumbnail="previews.thumbnail"
            @open="viewingSource = {...sourceById.get(metric.sourceId), sourcePage:metric.sourcePage}" />
          <button type="button" class="quiet" title="原件最大 8 MiB" @click="pickSource(metric)">添加照片 / PDF</button>
          <button type="button" class="quiet remove-metric" @click="askRemove(metric)">移除这项</button>
        </div>
      </fieldset>
      <p v-if="!metrics.length">{{ editing ? '当前没有可见指标。可更改体检人性别后保存。要删除整份报告，请返回档案。' : '至少添加一项指标后可保存。' }}</p>
      <button
        type="button"
        class="quiet"
        :disabled="metrics.length >= 250"
        @click="metrics.push(metricRow())"
      >
        ＋ 添加指标
      </button>
      <button v-if="!batchReviewId" type="button" class="quiet" :disabled="metrics.length >= 250" @click="openImport(true)">继续识别文件</button>
      <div class="actions">
        <button :disabled="busy">保存报告</button
        ><button
          type="button"
          class="quiet"
          :disabled="busy"
          @click="closeEditor"
        >
          取消
        </button>
        <button v-if="pendingDraftIds.length" type="button" class="quiet remove-metric"
          :disabled="busy" @click="discardPendingForm">删除整份表单</button>
      </div>
    </form>
    <SourceViewer v-if="viewingSource" :key="viewingSource.id"
      :source="viewingSource" :api="api" @close="viewingSource = null" />
    <dialog v-if="removeTarget" ref="removalDialog" class="remove-dialog" aria-labelledby="remove-title"
      @close="removeTarget = null">
      <h2 id="remove-title">移除{{ removeTarget.name ? '「' + removeTarget.name + '」' : '指标' }}</h2>
      <p v-if="removalSource">来源文件「{{ removalSource.name }}」关联了 {{ removalCount }} 项指标。</p>
      <p>更改将在保存报告后生效。</p>
      <div>
        <button type="button" class="quiet" autofocus @click="removalDialog.close()">取消</button>
        <button type="button" @click="removeMetrics(false)">仅移除这一项</button>
        <button v-if="removalSource" type="button" @click="removeMetrics(true)">移除此文件的全部 {{ removalCount }} 项</button>
      </div>
    </dialog>
    <BatchImport v-if="batchFiles.length && (view === 'import' || batchReviewId)" v-show="view === 'import'" ref="batchComponent" :files="batchFiles" :provider="provider" :file-routes="fileRoutes" :provider-label="providerLabel" :api="api" :concurrency="importConcurrency"
      @back="leaveImport" @resume="resumeBatchDraft" @preview="previewFile" />
    <form v-if="view === 'import' && !batchFiles.length" id="importer" @submit.prevent="recognize">
      <button
        type="button"
        class="quiet back"
        @click="leaveImport"
      >
        ← {{ appendImport ? '返回编辑' : '返回档案' }}
      </button>
      <h1>识别体检报告</h1>
      <label
        >文件用途<select v-model="fileKind" @change="prepareFile(false)">
          <option value="report">常规报告（尽量压缩到 100 KB 左右）</option>
          <option value="imaging">单独上传 CT / 核磁图片（保留原件）</option>
        </select></label
      >
      <label
        >选择报告照片或 PDF（原件最大 8 MiB）<input
          type="file"
          :accept="sourceFileTypes"
          :multiple="!appendImport"
          @change="read"
      /></label>
      <label v-if="selectedFile && !appendImport">追加照片或 PDF<input type="file" multiple :accept="sourceFileTypes" @change="read($event, true)" /></label>
      <p v-if="selectedFile">
        原文件：{{ selectedFile.name }} · {{ fileSize(selectedFile.size)
        }}<template v-if="sendFile && uploadFile"
          >；发送文件：{{ fileSize(uploadFile.size) }}</template
        >
        <button type="button" class="quiet" @click="previewFile(selectedFile)">查看原件</button>
      </p>
      <label>识别模型
        <select v-model="provider" :disabled="reading || !importProviders.length" @change="prepareFile(!sendFile)">
          <option v-for="p in importProviders" :key="p" :value="p">{{ providerLabel(p) }} · {{ sendFile ? '文件识别' : '文字识别' }}</option>
        </select>
      </label>
      <label v-if="fileKind !== 'imaging' && providers.length && (selectedFile || compatibleFiles.length)">识别方式
        <select :value="sendFile ? 'file' : 'text'" :disabled="reading" @change="selectInputMode"><option value="file">文件识别（PDF 或图片）</option><option value="text">仅发送文字</option></select>
      </label>
      <p v-if="!importProviders.length">{{ sendFile ? '当前没有支持所选文件类型的模型线路。' : '尚未配置识别模型。' }}</p>
      <p v-if="selectedFile">每份文件保留原件和识别表单，可在下次登录时继续核对。</p>
      <button v-if="sendFile && selectedFile?.type === 'application/pdf' && !source" type="button" class="quiet"
        :disabled="reading" @click="prepareFile(true, true)">读取本机文字以核对</button>
      <label v-if="importProviders.length && (!sendFile || selectedFile?.type !== 'application/pdf' || source)">
        {{ sendFile ? "本机识别文字（仅预览）" : "发送给模型的报告文字" }}
        <textarea v-model="source" rows="12" :readonly="sendFile || reading" @input="consent = false"
          :placeholder="sendFile ? '文字读取失败时仍可发送所选文件。' : '可选择文件提取文字，也可直接粘贴报告文字。请核对后再发送。'"></textarea>
      </label>
      <p>每份报告独立解析两次，有分歧时再核对一次。使用平台额度时，每人每条线路每天最多调用识别模型 12 次。使用个人密钥时按提供商规则计费。</p>
      <label
        ><input v-model="consent" type="checkbox" required />
        {{ sendFile ? "文件可能包含姓名等个人信息。同意将所选文件发送给模型" : "同意仅将上方报告文字发送给模型" }}</label
      ><button :disabled="reading || !importProviders.length || (sendFile ? !uploadFile : !source.trim())">
        开始识别</button
      ><button
        type="button"
        class="quiet"
        @click="leaveImport"
      >
        {{ awaitingComparison && selectedFile ? '返回，后台继续识别' : appendImport ? '取消本次识别' : '取消录入' }}
      </button>
      <RecognitionProgress v-if="awaitingComparison" :state="comparisonState" />
    </form>
    <p id="status" role="status">{{ status }}</p>
  </main>
</template>

<style scoped>
.intake-conflict { margin: 10px 0; padding: 10px 12px; border-left: 3px solid #ad602e; background: #fcf7f1; }
.intake-readings { display: flex; flex-wrap: wrap; gap: 8px 16px; margin-top: 6px; }
.intake-readings > * { flex: 1 1 140px; overflow-wrap: anywhere; }
</style>
