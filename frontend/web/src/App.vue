<script setup>
import { ref, computed } from "vue";
import { Capacitor } from "@capacitor/core";
const access = ref(""),
  token = ref(""),
  member = ref(""),
  reports = ref([]),
  selected = ref(""),
  report = ref(null),
  providers = ref([]),
  status = ref(""),
  view = ref("login"),
  busy = ref(false),
  editing = ref(null),
  day = ref(""),
  metrics = ref([]),
  source = ref(""),
  provider = ref(""),
  consent = ref(false),
  reading = ref(false);
let generation = 0,
  pending = null;
const base = import.meta.env.VITE_API_BASE_URL || "";
const fields = [
  ["name", "指标名称", "如：体重"],
  ["value", "原始结果", "如：65.2、<0.1 或阴性"],
  ["unit", "单位", "如：kg"],
  ["reference", "报告参考值", "按报告填写"],
];
const groups = computed(() => {
  const m = new Map();
  for (const row of report.value?.rows || []) {
    if (!m.has(row.section)) m.set(row.section, []);
    m.get(row.section).push(row);
  }
  return [...m];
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
  if (Capacitor.isNativePlatform() && !/^https:\/\//i.test(base))
    throw Error("请在构建时配置 HTTPS API 地址");
  return base.replace(/\/$/, "") + path;
}
async function api(path, options = {}) {
  const res = await fetch(endpoint(path), {
    cache: "no-store",
    ...options,
    headers: { Authorization: "Bearer " + access.value, ...options.headers },
  });
  if (!res.ok) {
    let msg = await res.text();
    try {
      const data = JSON.parse(msg);
      msg = typeof data?.error === "string" ? data.error : "";
    } catch {}
    throw Error(msg.trim() || "请求失败");
  }
  return res.json();
}
async function show() {
  const v = ++generation;
  report.value = null;
  status.value = "";
  if (!selected.value) return;
  try {
    const result = await api(
      "/api/report?id=" + encodeURIComponent(selected.value),
    );
    if (v === generation) report.value = result;
  } catch (e) {
    if (v === generation) status.value = e.message;
  }
}
async function login() {
  busy.value = true;
  access.value = token.value.trim();
  try {
    const a = await api("/api/archive");
    member.value = a.member;
    reports.value = a.reports;
    providers.value = a.providers;
    provider.value = a.providers[0] || "";
    selected.value = String(a.reports[0]?.id || "");
    token.value = "";
    view.value = "workspace";
    await show();
  } catch (e) {
    access.value = "";
    status.value = e.message;
  } finally {
    busy.value = false;
  }
}
function openEditor(item = null) {
  ++generation;
  editing.value = item;
  day.value = item?.day || today();
  metrics.value = (item?.metrics?.length ? item.metrics : [{}]).map((x) => ({
    name: x.name || "",
    value: x.value || "",
    unit: x.unit || "",
    reference: x.reference || "",
  }));
  view.value = "editor";
  status.value = "";
}
async function closeEditor() {
  view.value = "workspace";
  editing.value = null;
  await show();
}
async function save() {
  busy.value = true;
  let saved = false;
  try {
    await api(
      editing.value
        ? "/api/reports?id=" + encodeURIComponent(editing.value.id)
        : "/api/reports",
      {
        method: editing.value ? "PUT" : "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({
          day: day.value,
          metrics: metrics.value.map((x) =>
            Object.fromEntries(
              Object.entries(x).map(([k, v]) => [k, v.trim()]),
            ),
          ),
          revision: editing.value?.revision,
        }),
      },
    );
    saved = true;
    const a = await api("/api/archive");
    reports.value = a.reports;
    selected.value = String(
      a.reports.find((r) => r.day === day.value)?.id || "",
    );
    await closeEditor();
    status.value = "报告已保存";
  } catch (e) {
    if (saved) view.value = "workspace";
    status.value = saved ? "报告已保存，刷新后可查看。" : e.message;
  } finally {
    busy.value = false;
  }
}
function cancel() {
  pending?.abort();
  pending = null;
  reading.value = false;
}
function openImport() {
  cancel();
  source.value = "";
  consent.value = false;
  view.value = "import";
  status.value = "";
  ++generation;
}
async function read(event) {
  cancel();
  const file = event.target.files[0];
  source.value = "";
  consent.value = false;
  status.value = "";
  if (!file) return;
  if (file.size > 8 * 1024 * 1024) {
    status.value = "单份文件上限为 8 MB";
    return;
  }
  const c = (pending = new AbortController());
  reading.value = true;
  status.value = "正在本机读取报告文字…";
  try {
    const { readFile } = await import("./file-reader.js");
    const content = await readFile(file, c.signal, (m) => {
      if (!c.signal.aborted) status.value = m;
    });
    if (!c.signal.aborted) {
      source.value = content;
      status.value = "文字已读取，请核对并选择模型。";
    }
  } catch (e) {
    if (!c.signal.aborted) status.value = e.message;
  } finally {
    if (pending === c) reading.value = false;
  }
}
async function recognize() {
  if (!source.value.trim() || source.value.trim().length > 30000) {
    status.value = "请保留 1 至 30000 字的检查结果。";
    return;
  }
  cancel();
  const c = (pending = new AbortController());
  reading.value = true;
  status.value = "正在独立解析并比对结果，最多 3 次…";
  try {
    const draft = await api("/api/import/draft", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        text: source.value.trim(),
        provider: provider.value,
        consent: consent.value,
      }),
      signal: c.signal,
    });
    if (c.signal.aborted) return;
    openEditor({ day: draft.day, metrics: draft.metrics });
    editing.value = null;
    status.value =
      "已完成 " + draft.attempts + " 次识别，请对照原件核对后保存。";
  } catch (e) {
    if (!c.signal.aborted) status.value = e.message;
  } finally {
    if (pending === c) reading.value = false;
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
const val = (x) => (x ? [x.value, x.unit].filter(Boolean).join(" ") : "—");
</script>
<template>
  <header>
    <b class="brand"><span>✚</span> HealthyKeep</b><span>家庭体检档案</span>
  </header>
  <main>
    <form v-if="view === 'login'" @submit.prevent="login">
      <h1>查看体检报告</h1>
      <label
        >成员访问码<input
          v-model="token"
          type="password"
          required
          autocomplete="off" /></label
      ><button :disabled="busy">打开档案</button>
    </form>
    <div v-if="view === 'workspace'" id="workspace">
      <nav>
        <label
          >体检日期
          <select v-model="selected" @change="show">
            <option v-for="r in reports" :key="r.id" :value="String(r.id)">
              {{ r.day }}
            </option>
          </select></label
        >
        <div>
          <button @click="openImport">照片 / PDF 识别录入</button
          ><button class="quiet" @click="openEditor()">手动录入</button
          ><button
            class="quiet"
            :disabled="!selected"
            @click="openEditor(reports.find((r) => String(r.id) === selected))"
          >
            编辑报告</button
          ><button class="quiet" :disabled="!selected || busy" @click="remove">
            删除报告</button
          ><button :disabled="!report" @click="() => window.print()">
            打印报告</button
          ><button class="quiet" @click="() => location.reload()">退出</button>
        </div>
      </nav>
      <article>
        <div class="mast">
          <small>HEALTH EXAMINATION REPORT</small>
          <h1>健康体检报告</h1>
          <div id="metadata">
            {{ member }}
            <template v-if="report"
              >｜ {{ report.day }}
              <template v-if="report.previousDay"
                >｜ 对照日期 {{ report.previousDay }}</template
              ></template
            >
          </div>
        </div>
        <div v-if="!selected">还没有体检记录。</div>
        <template v-for="[name, rows] in groups" :key="name"
          ><h2>【{{ name }}】</h2>
          <table>
            <thead>
              <tr>
                <th
                  v-for="h in [
                    '项目',
                    '本次结果',
                    '参考值',
                    '上次结果',
                    '变化',
                  ]"
                  :key="h"
                >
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
                </td>
                <td>{{ item.current?.reference || "—" }}</td>
                <td>{{ val(item.previous) }}</td>
                <td>
                  {{ item.note }}
                  {{
                    item.delta === null
                      ? ""
                      : item.delta + " " + (item.current?.unit || "")
                  }}
                </td>
              </tr>
            </tbody>
          </table></template
        >
      </article>
    </div>
    <form v-if="view === 'editor'" id="editor" @submit.prevent="save">
      <h1>{{ editing ? "编辑体检报告" : "录入体检报告" }}</h1>
      <label
        >体检日期<input v-model="day" type="date" :max="today()" required
      /></label>
      <fieldset v-for="(metric, i) in metrics" :key="i">
        <legend>指标 {{ i + 1 }}</legend>
        <label v-for="[key, title, hint] in fields" :key="key"
          >{{ title
          }}<input
            v-model="metric[key]"
            :placeholder="hint"
            maxlength="80"
            :required="key === 'name' || key === 'value'" /></label
        ><button
          type="button"
          class="quiet"
          :disabled="metrics.length === 1"
          @click="metrics.splice(i, 1)"
        >
          移除这项
        </button>
      </fieldset>
      <button
        type="button"
        class="quiet"
        :disabled="metrics.length >= 250"
        @click="metrics.push({ name: '', value: '', unit: '', reference: '' })"
      >
        ＋ 添加指标
      </button>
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
      </div>
    </form>
    <form v-if="view === 'import'" id="importer" @submit.prevent="recognize">
      <h1>识别体检报告</h1>
      <label
        >报告照片或 PDF（单份最多 8 MB）<input
          type="file"
          accept="image/jpeg,image/png,image/webp,application/pdf"
          :disabled="reading"
          @change="read" /></label
      ><label
        >核对将要发送的文字<textarea
          v-model="source"
          rows="12"
          :readonly="reading"
          placeholder="选择文件读取文字，或直接粘贴报告。可先删除姓名等个人信息。"
        ></textarea></label
      ><label
        >识别模型
        <select v-model="provider">
          <option v-for="p in providers" :key="p">{{ p }}</option>
        </select></label
      >
      <p>每份独立解析两次，有分歧时再核对一次。每位成员每天最多调用 12 次。</p>
      <label
        ><input v-model="consent" type="checkbox" required />
        同意将上方文字发送给所选模型</label
      ><button :disabled="reading">开始识别</button
      ><button
        type="button"
        class="quiet"
        @click="
          cancel();
          closeEditor();
        "
      >
        取消录入
      </button>
    </form>
    <p id="status" role="status">{{ status }}</p>
  </main>
</template>
