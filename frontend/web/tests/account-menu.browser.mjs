import { createDecipheriv, randomBytes } from "node:crypto";
import assert from "node:assert/strict";
import { access, readFile } from "node:fs/promises";
import { createRequire } from "node:module";
import { after, before, describe, it } from "node:test";
import { fileURLToPath } from "node:url";
import { preview } from "vite";
import { PDFDocument } from "pdf-lib";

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
    "GET /api/import/pending": {sources:[]},
    "POST /api/summary/history": {cached:false,historyId:0},
    "POST /api/trend/history": {cached:false,historyId:0},
    "GET /api/analysis/history": {entries:[],hasMore:false,total:0},
    "GET /api/standards": { standards: [] },
    "DELETE /api/auth/token": {},
  };
  responses["GET /api/report/source/match"] = {sourceId:0};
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
  assert.equal(await account.getByRole("button", { name: "模型线路", exact:true }).count(), admin ? 1 : 0);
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
    await access(new URL("../dist/desktop.html", import.meta.url)).catch(error => {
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

  it("正式报告和打印默认折叠隐私行，切换日期后重新折叠", async () => {
    const page = await browser.newPage();
    const sample = {code:"private",name:"虚构私密项目",unit:"U",value:"4.2",isPrivate:true};
    const reports = ["2024-05-18","2023-05-18"].map((day,index) => ({id:index+1,day,sex:"unknown",metrics:[sample],sources:[]}));
    try {
      await mockAccountApi(page,"fixture",false);
      await page.route("**/api/archive", route => route.fulfill({json:{member:"fixture",reports,providers:[]}}));
      await page.route("**/api/report?*",route => route.fulfill({json:{day:reports[Number(new URL(route.request().url()).searchParams.get("id"))-1].day,
        rows:[{section:"虚构私密分组",name:sample.name,isPrivate:true,current:sample,previous:null,note:"首次记录"}]}}));
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("fixture");
      await page.getByLabel("密码",{exact:true}).fill("fixture-password");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      const expand = page.getByRole("button",{name:"展开隐私标签",exact:true});
      const row = page.locator("article").getByText(sample.name,{exact:true});
      await expand.waitFor();
      await page.emulateMedia({media:"print"});
      assert.equal(await row.count(),0);
      await page.emulateMedia({media:"screen"});
      await expand.click();
      await row.waitFor();
      await page.getByLabel("体检日期").selectOption("2");
      await expand.waitFor();
      assert.equal(await row.count(),0);
    } finally { await page.close(); }
  });
  it("管理员新增、编辑和停用模型线路，修改时使用列表的版本", async () => {
    const page = await browser.newPage();
    const routes = [], writes = [];
    try {
      await mockAccountApi(page, "fixture-admin", true);
      await page.route("**/api/admin/model-routes*",async route => {
        const req = route.request();
        if (req.method() === "GET") return route.fulfill({json:{routes}});
        const body = req.postDataJSON();
        writes.push({method:req.method(),revision:body.revision,id:new URL(req.url()).searchParams.get("id")});
        const saved = {...body,source:"dynamic",revision:(routes[0]?.revision || 0) + 1};
        routes.splice(0,1,saved);
        return route.fulfill({json:saved});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("fixture-admin");
      await page.getByLabel("密码",{exact:true}).fill("fixture-password");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await openAccountPage(page,page.locator("details.account-menu"),"模型线路");
      const button = name => page.getByRole("button",{name,exact:true});
      await button("新增线路").click();
      for (const [label,value] of [["线路 ID","SyntheticRoute"],["公共接口地址","https://example.invalid/public"],
        ["个人接口地址","https://example.invalid/personal"],["公共模型","synthetic-a"],["个人模型","synthetic-b"]]) {
        await page.getByLabel(label,{exact:true}).fill(value);
      }
      await page.getByLabel("支持图片",{exact:true}).check();
      await button("保存线路").click();
      const row = page.locator(".route-row").filter({hasText:"SyntheticRoute"});
      await row.getByRole("button",{name:"编辑"}).click();
      assert.ok(await page.getByLabel("线路 ID",{exact:true}).isDisabled());
      await page.getByLabel("支持 PDF",{exact:true}).check();
      await button("保存线路").click();
      await row.getByRole("button",{name:"停用"}).click();
      await row.getByRole("button",{name:"启用"}).waitFor();
      assert.equal(routes[0].enabled,false);
      assert.ok(routes[0].images && routes[0].pdf);
      assert.deepEqual(writes,[{method:"POST",revision:0,id:null},
        {method:"PUT",revision:1,id:"SyntheticRoute"},{method:"PUT",revision:2,id:"SyntheticRoute"}]);
    } finally { await page.close(); }
  });
  it("管理员从待审批选择服务档、完整权限或停用，管理员本人不显示改档按钮", async () => {
    const page = await browser.newPage();
    const applicant = {id:22,username:"fixture-applicant",status:"pending",admin:false};
    const administrator = {id:11,username:"fixture-admin",status:"approved",admin:true};
    const reviews = [];
    try {
      await mockAccountApi(page, administrator.username, true);
      await page.route("**/api/admin/accounts", route => route.fulfill({json:{accounts:[administrator,applicant]}}));
      await page.route("**/api/admin/review", route => {
        const review = route.request().postDataJSON();
        reviews.push(review);
        applicant.status = review.status;
        return route.fulfill({json:{status:review.status}});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号", {exact:true}).fill(administrator.username);
      await page.getByLabel("密码", {exact:true}).fill("fixture-password");
      await page.getByRole("button", {name:"登录",exact:true}).click();
      await openAccountPage(page, page.locator("details.account-menu"), "账号审核");
      const row = page.locator(".admin-row").filter({hasText:applicant.username});
      assert.equal(await row.getByRole("button").first().innerText(), "批准");
      assert.equal(await page.locator(".admin-row").filter({hasText:administrator.username}).getByRole("button").count(),0);
      for (const [button, expected] of [["仅开通服务","仅服务"],["批准","已批准"],["停用","已停用"]]) {
        await row.getByRole("button",{name:button,exact:true}).click();
        await row.getByText(new RegExp(expected)).waitFor();
      }
      assert.deepEqual(reviews, ["service_only","approved","rejected"].map(status => ({id:applicant.id,status})));
    } finally {
      await page.close();
    }
  });

  it("只有平台 DeepSeek 时也能给 DeepSeek 和 ChatGPT 各自设置加密个人密钥", async () => {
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
        const provider = new URL(req.url()).searchParams.get("provider");
        const json = {provider, configured: false};
        if (req.method() === "POST") Object.assign(json, {uploadKey: key.toString("hex"), version: 1});
        if (req.method() === "PUT") {
          submitted = {provider, input:req.postDataJSON()};
          json.configured = true;
        }
        await route.fulfill({json});
      });
      await page.goto("https://healthykeep.test/desktop.html");
      await page.getByLabel("账号", {exact: true}).fill("member");
      await page.getByLabel("密码", {exact: true}).fill("fixturepassword");
      await page.getByRole("button", {name: "登录", exact: true}).click();
      await openAccountPage(page, page.locator("details.account-menu"), "个人模型密钥");
      assert.equal(await page.getByRole("button", {name:"公共模型密钥"}).count(), 0);
      const input = page.getByLabel("个人 API key");
      assert.equal(await input.getAttribute("type"), "password");
      const select = page.getByLabel("提供商");
      assert.deepEqual(await select.locator("option").allTextContents(), ["DeepSeek", "ChatGPT (OpenAI API)"]);
      for (const provider of ["DeepSeek", "GPT"]) {
        await select.selectOption(provider);
        await input.fill(fixture);
        await page.getByRole("button", {name: "保存密钥"}).click();
        await page.getByText("已保存个人密钥").waitFor();
        assert.equal(await input.inputValue(), "");
        assert.equal(submitted.provider, provider);
        assert.deepEqual(Object.keys(submitted.input).sort(), ["envelope", "version"]);
        assert.ok(!JSON.stringify(submitted).includes(fixture));
        const body = Buffer.from(submitted.input.envelope, "hex");
        const decipher = createDecipheriv("aes-256-gcm", key, body.subarray(0,12));
        decipher.setAAD(Buffer.from(provider));
        decipher.setAuthTag(body.subarray(12,28));
        assert.equal(Buffer.concat([decipher.update(body.subarray(28)), decipher.final()]).toString(), fixture);
        await page.getByRole("button", {name: "撤销个人密钥"}).click();
        await page.getByText("已撤销个人密钥").waitFor();
      }
    } finally {
      await page.close();
    }
  });
  it("管理员单独管理公共模型密钥并使用公共信封", async () => {
    const page = await browser.newPage();
    try {
      await page.route("https://healthykeep.test/**", async route => {
        const response = await route.fetch({url: url + new URL(route.request().url()).pathname});
        await route.fulfill({response});
      });
      await mockAccountApi(page, "admin-fixture", true);
      const key = randomBytes(32), secret = randomBytes(24).toString("hex");
      let submitted, gatewayCalls = 0;
      await page.route("**/api/account/model-key?*", route => route.fulfill({json:{configured:false}}));
      await page.route("**/api/admin/model-key?*", async route => {
        gatewayCalls++;
        const req = route.request(), method = req.method();
        const body = {configured:method === "PUT"};
        if (method === "POST") Object.assign(body,{uploadKey:key.toString("hex"),version:1});
        if (method === "PUT") submitted = req.postDataJSON();
        await route.fulfill({json:body});
      });
      await page.goto("https://healthykeep.test/desktop.html");
      await page.getByLabel("账号", {exact:true}).fill("admin-fixture");
      await page.getByLabel("密码", {exact:true}).fill("fixturepassword");
      await page.getByRole("button", {name:"登录",exact:true}).click();
      await openAccountPage(page, page.locator("details.account-menu"), "个人模型密钥");
      assert.equal(gatewayCalls, 0, "公共状态只在选择公共模式后读取");
      await page.getByRole("button", {name:"公共模型密钥",exact:true}).click();
      await page.getByText("尚未配置公共模型密钥。").waitFor();
      const input = page.getByLabel("公共 API key");
      assert.equal(await input.getAttribute("type"), "password");
      await input.fill(secret);
      await page.getByRole("button", {name:"保存密钥"}).click();
      await page.getByText("已保存公共模型密钥", {exact:true}).waitFor();
      assert.equal(await input.inputValue(), "");
      assert.ok(!JSON.stringify(submitted).includes(secret));
      const bytes = Buffer.from(submitted.envelope,"hex");
      const decipher = createDecipheriv("aes-256-gcm",key,bytes.subarray(0,12));
      decipher.setAAD(Buffer.from("gateway:DeepSeek"));
      decipher.setAuthTag(bytes.subarray(12,28));
      assert.ok(Buffer.concat([decipher.update(bytes.subarray(28)),decipher.final()]).toString() === secret);
      await page.getByRole("button",{name:"撤销公共密钥"}).click();
      await page.getByText("已撤销公共模型密钥",{exact:true}).waitFor();
    } finally { await page.close(); }
  });

  it("个人 DeepSeek 可在原件和仅文字间切换，每次切换需重新同意", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page, "member", false);
      await page.route("**/api/archive", route => route.fulfill({json: {
        member: "member", reports: [], providers: ["DeepSeek"], documentProviders: ["DeepSeek"]
      }}));
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号", {exact: true}).fill("member");
      await page.getByLabel("密码", {exact: true}).fill("fixturepassword");
      await page.getByRole("button", {name: "登录", exact: true}).click();
      await page.getByRole("button", {name: "照片 / PDF 识别录入"}).click();
      assert.equal(await page.getByLabel("识别方式").inputValue(), "file");
      await page.getByLabel("同意将所选文件发送给模型").check();
      await page.getByLabel("识别方式").selectOption("text");
      const consent = page.getByLabel("同意仅将上方报告文字发送给模型");
      assert.equal(await consent.isChecked(), false);
      await consent.check();
      await page.getByLabel("识别方式").selectOption("file");
      assert.equal(await page.getByLabel("同意将所选文件发送给模型").isChecked(), false);
      const pdfDocument = await PDFDocument.create(); pdfDocument.addPage();
      const pdf = Buffer.from(await pdfDocument.save());
      let uploads = 0;
      await page.route("**/api/report/source?*", route => {
        if (route.request().method() === "GET") return route.fulfill({status:404, body:"无预览页"});
        if (route.request().method() === "PUT") return route.fulfill({json:{saved:true}});
        assert.deepEqual(route.request().postDataBuffer(),pdf);
        uploads++;
        return route.fulfill({json:{sourceId:57}});
      });
      const recognized = page.waitForRequest(request => request.url().includes("/api/import/draft?"));
      await page.route("**/api/import/draft?*", route => route.fulfill({json:{
        day:"2023-11-26",sex:"unknown",metrics:[{name:"体重",value:"60",unit:"kg"}],attempts:2
      }}));
      await page.locator('input[type="file"]').setInputFiles({name:"fixture.pdf",mimeType:"application/pdf",buffer:pdf});
      await page.getByLabel("同意将所选文件发送给模型").check();
      await page.getByRole("button",{name:"开始识别"}).click();
      const request = await recognized;
      assert.equal(new URL(request.url()).searchParams.get("id"),"57");
      assert.equal(request.postDataBuffer()?.length || 0,0);
      assert.equal(uploads,1);
    } finally {
      await page.close();
    }
  });

  it("从报告查看两页 PDF 并下载完整原件", async () => {
    const page = await browser.newPage();
    try {
      const pdfDocument = await PDFDocument.create(); pdfDocument.addPage([72,72]); pdfDocument.addPage([72,72]);
      const body = Buffer.from(await pdfDocument.save());
      const metric = {code:"weight",name:"体重",value:"60",unit:"kg",sourceId:43};
      const source = {id:43,fileId:4,name:"血常规原件.pdf",mimeType:"application/pdf"};
      const report = {id:1,day:"2023-11-26",metrics:[metric],sources:[source,{...source,id:44}]};
      await mockAccountApi(page, "member", false);
      await page.route("**/api/archive", route => route.fulfill({json:{member:"member",reports:[report],providers:[]}}));
      await page.route("**/api/report?*", route => route.fulfill({json:{day:report.day,rows:[{name:metric.name,current:metric,delta:null}]}}));
      let completeFetches = 0, pageFetches = 0;
      let interruptDownload = true;
      await page.route("**/api/report/source?id=43",route => { ++completeFetches; return route.fulfill({contentType:"application/pdf",body}); });
      await page.route("**/api/report/source?id=43&page=*", route => {
        ++pageFetches;
        if (interruptDownload) {
          interruptDownload = false;
          return route.abort("connectionreset");
        }
        assert.match(route.request().headers().authorization, /^Bearer /);
        return route.fulfill({contentType:"application/pdf",body});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号", {exact:true}).fill("member");
      await page.getByLabel("密码", {exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByText("本次报告的导入原件（1 份）",{exact:true}).waitFor();
      await page.getByRole("button",{name:"查看本次原件"}).click();
      await page.getByText("该指标未记录来源页码",{exact:true}).waitFor();
      await page.getByRole("button",{name:"重试"}).click();
      await page.getByLabel("PDF 第 1 页",{exact:true}).waitFor();
      await page.getByRole("button",{name:"下一页"}).click();
      await page.getByLabel("PDF 第 2 页",{exact:true}).waitFor();
      const beforeBack = pageFetches;
      await page.getByRole("button",{name:"上一页"}).click();
      await page.getByLabel("PDF 第 1 页",{exact:true}).waitFor();
      assert.equal(pageFetches,beforeBack);
      assert.equal(completeFetches,0);
      const pending = page.waitForEvent("download");
      await page.getByRole("button",{name:"下载完整原件"}).click();
      const download = await pending;
      assert.equal(download.suggestedFilename(),source.name);
      assert.deepEqual(await readFile(await download.path()),Buffer.from(body));
      await page.getByRole("button",{name:"关闭",exact:true}).click();
      await page.waitForFunction(() => !history.state?.healthykeepChild);
      await page.getByText(/本次报告的导入原件/).click();
      await page.getByRole("button",{name:/血常规原件.pdf · 查看与下载/}).click();
      await page.getByLabel("PDF 第 1 页",{exact:true}).waitFor();
      assert.equal(completeFetches,1);
      await page.getByRole("button",{name:"关闭",exact:true}).click();
      await page.waitForFunction(() => !history.state?.healthykeepChild);
      metric.sourcePage = 2;
      let originalRequests = 0;
      await page.route("**/api/report/source?id=43", route => {
        originalRequests++;
        return route.fulfill({contentType:"application/pdf",body});
      });
      await page.route("**/api/report/source?id=43&page=2", route => route.fulfill({contentType:"application/pdf",body}));
      await page.reload();
      if (await page.getByLabel("密码",{exact:true}).isVisible()) {
        await page.getByLabel("账号",{exact:true}).fill("member");
        await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
        await page.getByRole("button",{name:"登录",exact:true}).click();
      }
      await page.getByRole("button",{name:"查看本次第 2 页"}).click();
      await page.getByLabel("PDF 第 2 页",{exact:true}).waitFor();
      assert.equal(originalRequests,0);
      const full = page.waitForEvent("download");
      await page.getByRole("button",{name:"下载完整原件"}).click();
      assert.deepEqual(await readFile(await (await full).path()),Buffer.from(body));
      assert.equal(originalRequests,1);
    } finally {
      await page.close();
    }
  });

  it("登录提醒待确认 PDF，核对后保存到档案", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page,"member",false);
      const source = {id:43,name:"待确认血常规.pdf",mimeType:"application/pdf"};
      const draft = {day:"2023-11-26",sex:"unknown",metrics:[{name:"白细胞",value:"5",unit:"10^9/L",reference:""}]};
      let submission, releaseArchive;
      const gate = new Promise(resolve => { releaseArchive = resolve; });
      await page.route("**/api/archive",async route => {
        if (submission) await gate;
        return route.fulfill({json:{member:"member",reports:[],providers:[]}});
      });
      await page.route("**/api/import/pending",route => route.fulfill({json:{sources:submission ? [] : [source]}}));
      await page.route("**/api/import/pending?id=43",route => route.fulfill({json:draft}));
      await page.route("**/api/reports",route => {
        submission = route.request().postDataJSON();
        return route.fulfill({json:{saved:true,added:1,updated:0,ignored:0}});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByRole("button",{name:/核对未确认表单/}).click();
      await page.getByRole("button",{name:"核对表单"}).click();
      assert.equal(await page.getByLabel("指标来源").inputValue(),"43");
      await page.goBack();
      await page.getByRole("heading",{name:"待确认表单"}).waitFor();
      await page.getByRole("button",{name:"核对表单"}).click();
      await page.getByRole("button",{name:"返回待确认表单"}).click();
      await page.getByRole("button",{name:"核对表单"}).click();
      assert.equal(await page.getByLabel("体检日期").inputValue(),"2023-11-26");
      await page.getByRole("button",{name:"保存报告"}).click();
      await page.getByText("报告已保存，正在刷新档案…",{exact:true}).waitFor();
      releaseArchive();
      await page.getByRole("heading",{name:"健康体检报告"}).waitFor();
      assert.deepEqual(submission.confirmDraftIds,[43]);
      assert.equal(submission.metrics[0].sourceId,43);
    } finally {
      await page.close();
    }
  });

  it("核对草稿时可取消删除，失败保留表单，成功后重新登录不再提示", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page,"member",false);
      const source = {id:44,name:"测试原件.pdf",mimeType:"application/pdf"};
      let attempts = 0, discarded = false;
      await page.route("**/api/import/pending", route => {
        if (route.request().method() === "GET") return route.fulfill({json:{sources:discarded ? [] : [source]}});
        assert.equal(route.request().method(),"DELETE");
        assert.deepEqual(route.request().postDataJSON(),{sourceIds:[44]});
        if (++attempts === 1) return route.fulfill({status:503,contentType:"text/plain",body:"测试服务暂时不可用"});
        discarded = true;
        return route.fulfill({json:{deleted:true}});
      });
      await page.route("**/api/import/pending?id=44",route => route.fulfill({json:{
        day:"2023-11-26",metrics:[{name:"测试项目",value:"5",sourcePage:1}]
      }}));
      async function signIn() {
        await page.getByLabel("账号",{exact:true}).fill("member");
        await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
        await page.getByRole("button",{name:"登录",exact:true}).click();
      }
      await page.goto(url + "/desktop.html");
      await signIn();
      await page.getByRole("button",{name:/核对未确认表单/}).click();
      await page.getByRole("button",{name:"核对表单"}).click();
      const discard = page.getByRole("button",{name:"删除整份表单"});
      page.once("dialog",dialog => dialog.dismiss());
      await discard.click();
      assert.equal(attempts,0);
      page.once("dialog",dialog => dialog.accept());
      await discard.click();
      await page.getByText("测试服务暂时不可用",{exact:true}).waitFor();
      assert.equal(await page.getByLabel("指标名称").inputValue(),"测试项目");
      page.once("dialog",dialog => dialog.accept());
      await discard.click();
      await page.getByText("已删除待确认表单。",{exact:true}).waitFor();
      await page.getByRole("button",{name:"返回档案"}).click();
      await page.locator("details.account-menu summary").click();
      await page.getByRole("button",{name:"退出",exact:true}).click();
      const refreshed = page.waitForResponse(response => new URL(response.url()).pathname === "/api/import/pending");
      await signIn();
      assert.deepEqual(await (await refreshed).json(),{sources:[]});
      assert.equal(await page.getByRole("button",{name:"核对表单"}).count(),0);
    } finally { await page.close(); }
  });

  it("待确认列表断网后可重试，历史空正文结束加载", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page,"member",false);
      let recover = false;
      await page.route("**/api/import/pending",route => recover ? route.fulfill({json:{sources:[]}}) : route.abort("failed"));
      await page.route("**/api/analysis/history",route => route.fulfill({json:{entries:[{id:9,title:"早期分析记录"}],hasMore:false,total:1}}));
      await page.route("**/api/analysis/detail?id=9",route => route.fulfill({json:{summary:""}}));
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByRole("button",{name:/核对未确认表单/}).click();
      const panel = page.locator(".pending-imports");
      await panel.getByText("网络连接失败，请重试。",{exact:false}).waitFor();
      recover = true;
      await panel.getByRole("button",{name:"重新读取"}).click();
      await panel.getByText("暂无待确认表单。").waitFor();
      await page.getByRole("button",{name:"← 返回档案"}).click();
      await page.getByRole("button",{name:/查看历史记录/}).click();
      await page.getByRole("button",{name:/^编号 .*早期分析记录/}).click();
      await page.getByRole("heading",{name:"早期分析记录"}).waitFor();
      await page.getByText("这条记录没有分析正文。").waitFor();
    } finally { await page.close(); }
  });

  it("切换日期等待对比时立即显示所选报告原值，失败后可重试", async () => {
    const page = await browser.newPage();
    let release;
    const gate = new Promise(resolve => {release = resolve;});
    try {
      await mockAccountApi(page,"member",false);
      const reports = [{id:2,day:"2023-11-26",metrics:[]},{id:1,day:"2019-01-08",metrics:[{name:"历史原值",value:"12",unit:"kg"}]}];
      await page.route("**/api/archive",route => route.fulfill({json:{member:"member",reports,providers:[]}}));
      let requests = 0;
      await page.route("**/api/report?id=1",async route => {
        if (++requests === 1) { await gate; return route.abort("failed"); }
        return route.fulfill({json:{day:"2019-01-08",rows:[]}});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByLabel("体检日期").selectOption("1");
      const raw = page.getByRole("table",{name:"本次报告原值"});
      await raw.getByText("12 kg").waitFor();
      release();
      await page.getByText(/报告详情刷新失败/).waitFor();
      await raw.getByText("12 kg").waitFor();
      await page.getByRole("button",{name:"重试",exact:true}).click();
      await raw.waitFor({state:"hidden"});
      assert.equal(requests,2);
    } finally { release(); await page.close(); }
  });

  it("档案显示数量，历史目录按需读取完整分析", async () => {
    const page = await browser.newPage();
    try {
      let lists = 0, details = 0;
      await mockAccountApi(page,"member",false);
      await page.route("**/api/analysis/history", route => {
        ++lists;
        return route.fulfill({json:{entries:[{id:41,title:"中性粒细胞绝对值比对",provider:"GPT",scope:"source",
          throughDay:"2023-11-26",contextDay:"2019-01-08、2023-11-26",createdAt:1700000000}],hasMore:false,total:1}});
      });
      await page.route("**/api/analysis/detail?id=41", route => {
        ++details;
        return route.fulfill({json:{summary:"**变化**\n- 测试用历史分析正文\n- **第二条结论**"}});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      const loaded = page.waitForResponse(res => res.url().endsWith("/api/analysis/history"));
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await loaded;
      assert.equal(lists,1);
      assert.equal(details,0);
      await page.getByRole("button",{name:/查看历史记录/}).click();
      await page.getByRole("button",{name:/编号 1.*中性粒细胞绝对值比对/}).waitFor();
      assert.match(await page.locator(".history-date").textContent(), /^2023年11月\d+日/);
      assert.equal(details,0);
      await page.getByRole("button",{name:/^编号 1.*中性粒细胞绝对值比对/}).click();
      await page.getByRole("heading",{name:"中性粒细胞绝对值比对"}).waitFor();
      await page.getByText(/ChatGPT.*所选导入文件.*2023-11-26/).waitFor();
      await page.getByText("关联日期 2019-01-08、2023-11-26").waitFor();
      const answer = page.locator(".analysis-answer");
      await answer.waitFor();
      assert.deepEqual(await answer.locator(":scope > *").allTextContents(),["变化","测试用历史分析正文","第二条结论"]);
      assert.equal(await answer.locator("strong").textContent(),"第二条结论");
      assert.equal(await page.getByRole("button",{name:"下一条"}).count(),0);
      assert.equal(details,1);
      await page.goBack();
      await page.getByRole("heading",{name:"历史分析记录"}).waitFor();
      await page.waitForFunction(() => document.activeElement?.id === "analysis-record-41");
      await page.goBack();
      await page.getByRole("button",{name:"查看历史记录（1）"}).waitFor();
      assert.equal(await page.getByText("测试用历史分析正文").count(),0);
    } finally {
      await page.close();
    }
  });

  it("档案入口展示完整数量，待确认列表与跨页历史均可进入和返回", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page,"member",false);
      const pendingRows = [
        {id:43,name:"第一份待确认.pdf",mimeType:"application/pdf"},
        {id:44,name:"第二份待确认.pdf",mimeType:"application/pdf"}
      ];
      await page.route("**/api/import/pending",route => route.fulfill({json:{sources:pendingRows}}));
      const calls = [];
      const entries = Array.from({length:23},(_,i)=>({id:23-i,title:`合成历史 ${23-i}`}));
      await page.route("**/api/analysis/history**",route => {
        const cursor = new URL(route.request().url()).searchParams.get("id");
        calls.push(cursor);
        if (cursor === null) return route.fulfill({json:{entries:entries.slice(0,20),hasMore:true,total:23}});
        assert.equal(cursor,"4");
        return route.fulfill({json:{entries:entries.slice(20),hasMore:false,total:23}});
      });
      const detailCalls = [];
      const nineLines = Array.from({length:9}, (_,index) => "合成 GGT 分析第 " + (index+1) + " 段");
      await page.route("**/api/analysis/detail?*",route => {
        const id = Number(new URL(route.request().url()).searchParams.get("id"));
        if (id === 12 && !detailCalls.includes(id)) {
          detailCalls.push(id);
          return route.fulfill({status:503,contentType:"text/plain",body:"这条分析暂时读取失败"});
        }
        detailCalls.push(id);
        return route.fulfill({json:{summary:id === 1 ? nineLines.join("\n") : "完整正文 " + id}});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByRole("button",{name:"核对未确认表单（2）",exact:true}).waitFor();
      await page.getByRole("button",{name:"查看历史记录（23）",exact:true}).waitFor();
      assert.deepEqual(calls,[null],"档案只应请求历史首页，不预取其余页");
      await page.getByRole("button",{name:"核对未确认表单（2）",exact:true}).click();
      await page.getByRole("heading",{name:"待确认表单"}).waitFor();
      await page.getByText("第一份待确认.pdf").waitFor();
      await page.getByText("第二份待确认.pdf").waitFor();
      await page.getByRole("button",{name:"← 返回档案"}).click();
      await page.getByRole("button",{name:"查看历史记录（23）",exact:true}).click();
      await page.getByRole("heading",{name:"历史分析记录"}).waitFor();
      await page.getByRole("button",{name:/编号 23.*合成历史 1/}).waitFor();
      const records = page.locator(".history-link");
      assert.deepEqual(await records.locator("strong").allTextContents(),entries.map(entry => entry.title));
      assert.deepEqual(detailCalls,[],"目录不读取任何正文");
      assert.ok(calls.includes("4"),"应根据首页最后一项的 id 获取第二页");
      await page.getByRole("button",{name:/^编号 .*合成历史 12$/}).click();
      await page.getByText("这条分析暂时读取失败").waitFor();
      await page.getByRole("button",{name:"重试"}).click();
      await page.getByText("完整正文 12",{exact:true}).waitFor();
      assert.deepEqual(detailCalls,[12,12]);
      await page.getByRole("button",{name:"← 返回历史记录"}).click();
      await page.getByRole("button",{name:/编号 23.*合成历史 1/}).click();
      await page.getByText(nineLines[8],{exact:true}).waitFor();
      assert.deepEqual(await page.locator(".analysis-answer > p").allTextContents(),nineLines);
      await page.getByRole("button",{name:"← 返回历史记录"}).click();
      await page.getByRole("button",{name:"← 返回档案"}).click();
      await page.getByRole("button",{name:"查看历史记录（23）",exact:true}).waitFor();
    } finally { await page.close(); }
  });

  it("离开详情会停止未完成的读取，再次打开只读取所选正文", async () => {
    const page = await browser.newPage();
    let release;
    const gate = new Promise(resolve => {release = resolve;});
    try {
      await mockAccountApi(page,"member",false);
      const entries = [{id:9,title:"记录 9"},{id:8,title:"记录 8"}];
      await page.route("**/api/analysis/history",route => route.fulfill({json:{entries,hasMore:false,total:2}}));
      let attempted = 0;
      await page.route("**/api/analysis/detail?*",async route => {
        ++attempted;
        const id = new URL(route.request().url()).searchParams.get("id");
        if (id === "9") await gate;
        await route.fulfill({json:{summary:"记录正文 " + id}}).catch(() => {});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByRole("button",{name:"查看历史记录（2）",exact:true}).click();
      const pending = page.waitForRequest(request => request.url().endsWith("/api/analysis/detail?id=9"));
      await page.getByRole("button",{name:/^编号 .*记录 9$/}).click();
      await pending;
      await page.getByRole("button",{name:"← 返回历史记录"}).click();
      await page.getByRole("button",{name:/^编号 .*记录 8$/}).click();
      await page.getByText("记录正文 8").waitFor();
      release();
      assert.equal(await page.getByText("记录正文 9").count(),0);
      assert.equal(attempted,2);
    } finally { release(); await page.close(); }
  });

  it("同名历史记录按编号删除，取消和失败都保留记录", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page, "member", false);
      const entries = [{id:83, title:"合成指标比对", createdAt:1700200000}, {id:82, title:"合成指标比对", createdAt:1700000000}];
      const deletes = [], details = [];
      await page.route("**/api/analysis/history**", async route => {
        if (route.request().method() === "GET") return route.fulfill({json:{entries, total:entries.length, hasMore:false}});
        const id = Number(new URL(route.request().url()).searchParams.get("id"));
        assert.equal(route.request().method(), "DELETE");
        deletes.push(id);
        if (deletes.length === 1) return route.fulfill({status:503, contentType:"text/plain", body:"暂时无法删除"});
        assert.equal(id, 82);
        entries.splice(entries.findIndex(entry => entry.id === id), 1);
        return route.fulfill({json:{deleted:true}});
      });
      await page.route("**/api/analysis/detail?*", route => {
        details.push(new URL(route.request().url()).searchParams.get("id"));
        return route.fulfill({json:{summary:"保留版本的正文"}});
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByRole("button",{name:"查看历史记录（2）"}).click();
      const row = page.locator(".history-list li").filter({has:page.locator("#analysis-record-82")});
      const stamp = await row.locator(".history-date").innerText();
      const remove = row.getByRole("button",{name:/^删除/});
      async function confirmDelete(accept) {
        let message = "";
        page.once("dialog", async dialog => {
          message = dialog.message();
          if (accept) await dialog.accept();
          else await dialog.dismiss();
        });
        await remove.click();
        assert.ok(message.includes("合成指标比对") && message.includes(stamp));
      }
      await confirmDelete(false);
      assert.deepEqual(deletes, []);
      await confirmDelete(true);
      await page.getByRole("alert").filter({hasText:"暂时无法删除"}).waitFor();
      assert.equal(await page.locator(".history-link").count(), 2);
      await confirmDelete(true);
      await row.waitFor({state:"detached"});
      assert.deepEqual(deletes, [82, 82]);
      assert.deepEqual(details, []);
      await page.locator("#analysis-record-83").click();
      await page.getByText("保留版本的正文").waitFor();
      assert.deepEqual(details, ["83"]);
      await page.getByRole("button",{name:"← 返回历史记录"}).click();
      await page.getByRole("button",{name:"← 返回档案"}).click();
      await page.getByRole("button",{name:"查看历史记录（1）",exact:true}).waitFor();
    } finally { await page.close(); }
  });

  it("两个档案入口在空列表时仍可用且不显示数量", async () => {
    const page = await browser.newPage();
    try {
      await mockAccountApi(page,"member",false);
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号",{exact:true}).fill("member");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      const requests = [page.waitForResponse(r=>r.url().endsWith("/api/import/pending")),
        page.waitForResponse(r=>r.url().endsWith("/api/analysis/history"))];
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await Promise.all(requests);
      await page.getByRole("button",{name:"核对未确认表单",exact:true}).click();
      await page.getByText("暂无待确认表单。").waitFor();
      await page.getByRole("button",{name:"← 返回档案"}).click();
      await page.getByRole("button",{name:"查看历史记录",exact:true}).click();
      await page.getByText("暂无分析记录。").waitFor();
      await page.getByRole("button",{name:"← 返回档案"}).click();
      await page.getByRole("heading",{name:"健康体检报告"}).waitFor();
    } finally { await page.close(); }
  });

  it("趋势分析只提供三档，所选日期、预览和确认范围同步", async () => {
    const page = await browser.newPage();
    try {
      const neut = {code:"raw/neut", name:"中性粒细胞绝对值", value:"1.3", unit:"10^9/L", reference:"1.8—6.3", sourceId:4};
      const reports = [
        {id:2,day:"2023-11-26",metrics:[neut,{...neut,code:"wbc",name:"同源白细胞"},{...neut,code:"extra",name:"手录项目",sourceId:0}]},
        {id:1,day:"2019-01-08",metrics:[{...neut,value:"2.9",sourceId:7}]}
      ];
      await mockAccountApi(page, "member", false);
      await page.route("**/api/archive", route => route.fulfill({json:{member:"member",reports,providers:["DeepSeek"]}}));
      await page.route("**/api/report?*", route => route.fulfill({json:{day:reports[0].day,rows:[{name:neut.name,current:neut,delta:null}]}}));
      await page.addInitScript(() => {
        const fetchOriginal = window.fetch;
        window.fetch = (path, options) => {
          if (path !== "/api/trend") return fetchOriginal(path,options);
          window.trendPayload = JSON.parse(options.body);
          const stream = new ReadableStream({start(controller) {
            window.trendEvent = (event, data) => controller.enqueue(new TextEncoder().encode(
              "event: " + event + "\ndata: " + JSON.stringify(data) + "\n\n"));
            window.trendEvent("progress",{round:0,phase:"waiting"});
          }});
          return Promise.resolve(new Response(stream,{headers:{"Content-Type":"text/event-stream"}}));
        };
      });
      await page.goto(url + "/desktop.html");
      await page.getByLabel("账号", {exact:true}).fill("member");
      await page.getByLabel("密码", {exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByRole("button",{name:"中性粒细胞绝对值的历史趋势"}).click();
      const scope = page.getByLabel("分析范围");
      const consent = page.getByRole("checkbox", {name:/同意将当前指标历史/});
      assert.equal(await scope.locator("option").count(),3);
      assert.equal(await scope.inputValue(),"metric");
      await consent.check();
      await scope.selectOption("source");
      assert.equal(await consent.isChecked(),false);
      await page.getByText("查看附加发送的指标（2 项）").click();
      await page.getByText(/同源白细胞 ·/).waitFor();
      assert.equal(await page.getByText(/手录项目 ·/).count(),0);
      await consent.check();
      await page.getByRole("checkbox",{name:/2019-01-08/}).check();
      await page.getByText("查看附加发送的指标（3 项）").waitFor();
      assert.equal(await consent.isChecked(),false);
      await scope.selectOption("report");
      await page.getByRole("checkbox",{name:/2019-01-08/}).check();
      await page.getByText(/手录项目 ·/).waitFor();
      await consent.check();
      const submit = page.getByRole("button",{name:"分析趋势并给出建议"});
      await submit.evaluate(button => button.scrollIntoView({block:"end"}));
      await submit.click();
      const progress = page.getByRole("progressbar", {name:"趋势分析进度"});
      await progress.waitFor();
      assert.ok(await progress.evaluate(bar => {
        const bounds = bar.getBoundingClientRect();
        const dialog = bar.closest("dialog").getBoundingClientRect();
        return bounds.top >= dialog.top && bounds.bottom <= dialog.bottom;
      }), "提交后进度条应在弹窗可见区域内");
      await page.getByText("等待模型输出",{exact:true}).waitFor();
      await page.evaluate(() => window.trendEvent("progress",{round:0,phase:"output",chunks:9}));
      await page.getByText(/已收到 9 个输出片段/).waitFor();
      await page.evaluate(() => window.trendEvent("result",{summary:"合成结果",cached:false}));
      await page.getByText("合成结果").waitFor();
      assert.equal(await progress.count(),0);
      assert.deepEqual(await page.evaluate(() => window.trendPayload),{scope:"report",days:[reports[0].day,reports[1].day],code:neut.code,throughDay:reports[0].day,provider:"DeepSeek",consent:true});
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
            window.sendProgress("progress", {round:2,parallel:true,phase:"waiting"});
          }});
          return Promise.resolve(new Response(stream,{headers:{"Content-Type":"text/event-stream"}}));
        };
      });
      await page.goto(url + "/desktop.html");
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
      await page.getByText("前两轮并行识别 · 等待模型输出").waitFor();
      await page.evaluate(() => window.sendProgress("progress",{round:2,parallel:true,phase:"output",chunks:8}));
      await page.getByText("前两轮并行识别 · 模型正在输出").waitFor();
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
        await page.goto(url + "/desktop.html");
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
          await page.goto(url + "/desktop.html");
          const preferences = page.locator("details.login-memory");
          const toggle = preferences.locator("summary");
          assert.equal(await preferences.getAttribute("open"), null);
          assert.match(await toggle.innerText(), /只记账号/);
          await toggle.click();
          for (const name of ["记住账号和密码","不保存","只记账号"]) {
            await preferences.getByRole("radio", {name,exact:true}).check();
            assert.ok((await toggle.innerText()).includes(name));
          }
          assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth + 1));
          await toggle.click();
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
