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
    "GET /api/archive": { member, admin, reports: [], providers: [] },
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

  for (const admin of [false, true]) {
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
