import { createDecipheriv, randomBytes } from "node:crypto";
import assert from "node:assert/strict";
import { access } from "node:fs/promises";
import { createRequire } from "node:module";
import { after, before, describe, it } from "node:test";
import { fileURLToPath } from "node:url";
import { preview } from "vite";

// createRequire also resolves Playwright from an external installation via NODE_PATH.
const require = createRequire(import.meta.url);

function loadPlaywright() {
  try {
    return require("playwright");
  } catch (error) {
    throw new Error("请安装 Playwright，并将其 node_modules 目录加入 NODE_PATH。", { cause: error });
  }
}

async function mockAccountApi(page, member, admin) {
  const calls = [];
  const responses = {
    "POST /api/auth/token": { token: "account-menu-fixture", admin },
    "GET /api/archive": { member, admin, reports: [], providers: ["DeepSeek"] },
    "GET /api/standards": { standards: [] },
    "DELETE /api/auth/token": {},
  };
  if (admin) responses["GET /api/admin/accounts"] = { accounts: [] };
  await page.route("**/api/**", async route => {
    const request = route.request();
    const call = request.method() + " " + new URL(request.url()).pathname;
    calls.push(call);
    if (Object.hasOwn(responses, call)) {
      await route.fulfill({ json: responses[call] });
    } else {
      await route.fulfill({ status: 404, body: "Unexpected request: " + call });
    }
  });
  return calls;
}

async function checkMenu(page, workspace, account, member, admin) {
  const trigger = account.locator("summary");
  const standardsTab = workspace.getByRole("button", { name: "指标标准库", exact: true });
  const passwordAction = account.getByRole("button", { name: "修改密码" });
  await trigger.waitFor();
  const caption = await trigger.innerText();
  assert.ok(caption.includes(member), "菜单应显示完整账号文本");
  assert.ok(caption.includes(admin ? "管理员" : "普通用户"), "菜单应显示当前角色");
  assert.equal(await page.locator("details.account-menu").count(), 1);
  await trigger.click();
  await passwordAction.waitFor();
  assert.equal(await account.getByRole("button", { name: "账号审核" }).count(), admin ? 1 : 0);
  assert.equal(await page.getByRole("button", { name: "指标标准库", exact: true }).count(), 1);

  const viewportWidth = page.viewportSize().width;
  for (const element of [workspace, trigger, passwordAction]) {
    const box = await element.boundingBox();
    assert.ok(box && box.x >= -1 && box.x + box.width <= viewportWidth + 1, "工作台导航超出屏幕");
  }
  const tabBox = await standardsTab.boundingBox();
  const triggerBox = await trigger.boundingBox();
  assert.ok(triggerBox.y >= tabBox.y + tabBox.height - 1 || triggerBox.x >= tabBox.x + tabBox.width - 1,
    "账号名称与页签重叠");
  const overflow = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
  assert.ok(overflow <= 1, `页面横向溢出 ${overflow}px`);

  await page.keyboard.press("Escape");
  await passwordAction.waitFor({ state: "hidden" });
  assert.equal(await trigger.evaluate(element => element === document.activeElement), true, "关闭后焦点应回到账号");
  await trigger.click();
  await passwordAction.waitFor();
  await page.locator("header").click({ position: { x: 1, y: 1 } });
  await passwordAction.waitFor({ state: "hidden" });
}

async function openAccountPage(page, account, label) {
  await account.locator("summary").click();
  await account.getByRole("button", { name: label }).click();
  await page.getByRole("heading", { name: label }).waitFor();
}

describe("工作台账号菜单", () => {
  let server, browser, url;
  before(async () => {
    const { chromium } = loadPlaywright();
    await access(new URL("../dist/index.html", import.meta.url)).catch(error => {
      throw new Error("请先运行 npm --prefix frontend/web run build 生成待测页面。", { cause: error });
    });
    server = await preview({
      root: fileURLToPath(new URL("../", import.meta.url)),
      configFile: false,
      logLevel: "error",
      preview: { host: "127.0.0.1", port: 0 },
    });
    url = "http://127.0.0.1:" + server.httpServer.address().port;
    browser = await chromium.launch({ channel: process.env.HK_BROWSER_CHANNEL || undefined });
  });
  after(async () => {
    try {
      await browser?.close();
    } finally {
      await server?.close();
    }
  });

  it("个人密钥只提交账号绑定的 AES-GCM 密文", async () => {
    const page = await browser.newPage();
    try {
      await page.route("https://healthykeep.test/**", async route => {
        const response = await route.fetch({url: url + new URL(route.request().url()).pathname});
        await route.fulfill({response});
      });
      await mockAccountApi(page, "member", false);
      const key = randomBytes(32), fixture = randomBytes(24).toString("hex");
      let submitted = null;
      await page.route("**/api/account/model-key?*", async route => {
        const req = route.request();
        const json = {provider: "DeepSeek", configured: false};
        if (req.method() === "POST") Object.assign(json, {uploadKey: key.toString("hex"), version: 1});
        if (req.method() === "PUT") {
          submitted = req.postDataJSON();
          json.configured = true;
        }
        await route.fulfill({json});
      });
      await page.goto("https://healthykeep.test/");
      await page.getByLabel("账号", {exact: true}).fill("member");
      await page.getByLabel("密码", {exact: true}).fill("fixturepassword");
      await page.getByRole("button", {name: "登录", exact: true}).click();
      await openAccountPage(page, page.locator("details.account-menu"), "个人模型密钥");
      const input = page.getByLabel("个人 API key");
      assert.equal(await input.getAttribute("type"), "password");
      await input.fill(fixture);
      await page.getByRole("button", {name: "保存密钥"}).click();
      await page.getByText("已保存个人密钥").waitFor();
      assert.equal(await input.inputValue(), "");
      assert.deepEqual(Object.keys(submitted).sort(), ["envelope", "version"]);
      assert.ok(!JSON.stringify(submitted).includes(fixture));
      const body = Buffer.from(submitted.envelope, "hex");
      const decipher = createDecipheriv("aes-256-gcm", key, body.subarray(0,12));
      decipher.setAAD(Buffer.from("DeepSeek"));
      decipher.setAuthTag(body.subarray(12,28));
      assert.equal(Buffer.concat([decipher.update(body.subarray(28)), decipher.final()]).toString(), fixture);
      await page.getByRole("button", {name: "撤销个人密钥"}).click();
      await page.getByText("已撤销个人密钥").waitFor();
    } finally {
      await page.close();
    }
  });
  it("仅有文字模型时可核对并发送报告文字", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page, "member", false);
      await page.addInitScript(() => {
        const baseFetch = window.fetch;
        window.fetch = (path, options) => {
          if (path !== "/api/import/draft") return baseFetch(path, options);
          window.submission = JSON.parse(options.body);
          const stream = new ReadableStream({start(controller) {
            const encoder = new TextEncoder();
            window.sendProgress = (event, payload) => controller.enqueue(encoder.encode("event: " + event + "\ndata: " + JSON.stringify(payload) + "\n\n"));
            window.sendProgress("progress", {round:1,phase:"waiting"});
          }});
          return Promise.resolve(new Response(stream,{headers:{"Content-Type":"text/event-stream"}}));
        };
      });
      await page.goto(url);
      await page.getByLabel("账号", {exact: true}).fill("member");
      await page.getByLabel("密码", {exact: true}).fill("fixturepassword");
      await page.getByRole("button", {name: "登录", exact: true}).click();
      await page.getByRole("button", {name: "照片 / PDF 识别录入"}).click();
      assert.equal(await page.getByLabel("识别模型").inputValue(), "DeepSeek");
      await page.getByLabel("发送给模型的报告文字").fill("体重 60 kg");
      await page.getByLabel("同意仅将上方报告文字发送给模型").check();
      await page.getByRole("button", {name: "开始识别"}).click();
      const progress = page.getByRole("progressbar", {name: "正在等待比对结果"});
      await progress.waitFor();
      await page.getByRole("timer").filter({hasText: /已等待 [1-9]\d* 秒/}).waitFor();
      await page.getByText("第 1 轮识别 · 等待模型输出").waitFor();
      await page.evaluate(() => window.sendProgress("progress",{round:2,phase:"output",chunks:8}));
      await page.getByText("第 2 轮识别 · 模型正在输出").waitFor();
      await page.getByText(/已收到 8 个输出片段/).waitFor();
      await page.evaluate(() => window.sendProgress("result",{day:"2025-01-01",sex:"unknown",attempts:2,metrics:[{name:"体重",value:"60",unit:"kg",reference:""}]}));
      await page.getByText(/已完成 2 次识别/).waitFor();
      assert.equal(await progress.count(), 0);
      assert.deepEqual(await page.evaluate(() => window.submission), {provider: "DeepSeek", consent: true, text: "体重 60 kg"});
    } finally {
      await page.close();
    }
  });

  for (const admin of [false, true]) {
    it(`未匹配指标规则入口 · ${admin ? "管理员" : "普通成员"}`, async () => {
      const page = await browser.newPage();
      try {
        const metric = {code: "raw/中性粒细胞绝对值", name: "中性粒细胞绝对值", value: "2.7", unit: "10^9/L"};
        const report = {id: 1, day: "2026-12-01", sex: "female", metrics: [metric]};
        await mockAccountApi(page, "member", admin);
        await page.route("**/api/archive", route => route.fulfill({json: {member: "member", admin, reports: [report], providers: []}}));
        await page.route("**/api/report?*", route => route.fulfill({json: {...report, rows: [{
          name: metric.name, section: "其他检查", current: metric, previous: metric, delta: null, note: "未配置该项目规则，仅列原值"
        }]}}));
        await page.goto(url);
        await page.getByLabel("账号", {exact: true}).fill("member");
        await page.getByLabel("密码", {exact: true}).fill("fixturepassword");
        await page.getByRole("button", {name: "登录", exact: true}).click();
        await page.getByText("未配置该项目规则，仅列原值").waitFor();
        const action = page.getByRole("button", {name: "设置项目规则"});
        assert.equal(await action.count(), admin ? 1 : 0);
        if (admin) {
          await action.click();
          assert.equal(await page.getByLabel("原始检查名称或关键词").inputValue(), metric.name);
          assert.equal(await page.getByLabel("报告单位（选填）").inputValue(), metric.unit);
          assert.equal(await page.getByLabel("关键词所在报告的体检人性别").inputValue(), "female");
          await page.getByLabel("归入标准项目").selectOption("#new");
          assert.equal(await page.getByLabel("标准小项目名称").inputValue(), metric.name);
        }
      } finally {
        await page.close();
      }
    });
    for (const width of [320, 1440]) {
      it(`${admin ? "管理员" : "普通用户"} · ${width}px`, async () => {
        const member = width === 320 ? "healthykeep" + "x".repeat(60) : "healthykeep_user";
        const page = await browser.newPage({ viewport: { width, height: 950 } });
        page.setDefaultTimeout(8000);
        const errors = [];
        page.on("pageerror", error => errors.push(error.message));
        try {
          const calls = await mockAccountApi(page, member, admin);
          await page.goto(url);
          await page.getByLabel("账号", { exact: true }).fill(member);
          await page.getByLabel("密码", { exact: true }).fill("fixturepassword");
          await page.getByRole("button", { name: "登录", exact: true }).click();
          const workspace = page.getByRole("navigation", { name: "工作台" });
          const account = workspace.locator("details.account-menu");
          await checkMenu(page, workspace, account, member, admin);
          await openAccountPage(page, account, "修改密码");
          await page.getByRole("button", { name: "返回档案", exact: false }).click();
          await page.getByRole("heading", { name: "健康体检报告" }).waitFor();

          await workspace.getByRole("button", { name: "指标标准库" }).click();
          const standards = page.getByRole("heading", { name: "指标标准库" });
          await standards.waitFor();
          assert.equal(await page.getByRole("button", { name: "新建标准项目" }).count(), admin ? 1 : 0);
          await checkMenu(page, workspace, account, member, admin);
          const search = page.getByRole("searchbox", { name: "搜索标准库" });
          await search.fill("体重");
          await openAccountPage(page, account, "修改密码");
          await page.getByRole("button", { name: "取消", exact: true }).click();
          await standards.waitFor();
          await openAccountPage(page, account, "修改密码");
          await page.goBack();
          await standards.waitFor();
          assert.equal(await search.inputValue(), "体重");
          if (admin) {
            await openAccountPage(page, account, "账号审核");
            await page.getByRole("button", { name: /返回/ }).first().click();
            await standards.waitFor();
            assert.equal(await search.inputValue(), "体重");
          }
          assert.equal(calls.filter(call => call === "GET /api/admin/accounts").length, admin ? 1 : 0);
          await page.goBack();
          await page.getByRole("heading", { name: "健康体检报告" }).waitFor();
          await account.locator("summary").click();
          await account.getByRole("button", { name: "退出" }).click();
          await page.getByRole("button", { name: "登录", exact: true }).waitFor();
          assert.equal(await page.locator("details.account-menu").count(), 0);
          assert.equal(calls.filter(call => call === "DELETE /api/auth/token").length, 1);
          assert.deepEqual(errors, []);
        } finally {
          await page.close();
        }
      });
    }
  }
});
