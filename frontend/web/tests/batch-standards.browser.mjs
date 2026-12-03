import assert from "node:assert/strict";
import {access} from "node:fs/promises";
import {createRequire} from "node:module";
import {before, after, describe, it} from "node:test";
import {fileURLToPath} from "node:url";
import {preview} from "vite";
const require = createRequire(import.meta.url);

describe("管理员批量归类", () => {
  let server, browser, url;
  before(async () => {
    await access(new URL("../dist/index.html", import.meta.url));
    server = await preview({root:fileURLToPath(new URL("../",import.meta.url)),configFile:false,logLevel:"error",preview:{host:"127.0.0.1",port:0}});
    url = "http://127.0.0.1:" + server.httpServer.address().port;
    browser = await require("playwright").chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined});
  });
  after(async () => { await browser?.close(); await server?.close(); });
  async function setup(page, admin, quota = false, options = {}) {
    const standards = [{code:"fpg",group:"血糖",name:"空腹血糖",units:["mmol/L"],keywords:[],policy:"numeric",sexScope:"all"}];
    if (options.privateTag) standards.push({code:"private",group:"合成隐私分组",name:"合成隐私标签",keywords:["模拟私密别名"],units:["U"],policy:"numeric",sexScope:"all",isPrivate:true});
    const metrics = [
      ["空腹血葡萄糖","mmol/L"], ["PR间期","ms"], ["同名项目","mg/L"], ["同名项目","mmol/L"],
      ["待建议一","mg/L"], ["待建议二","mg/L"]
    ].map(([name,unit])=>({code:"raw/"+name,name,unit,value:"1"}));
    if (options.units) {
      standards.push({code:"viscosity",group:"流变",name:"血液黏度",units:["MPa"],keywords:[],policy:"numeric",sexScope:"all"});
      metrics.push({code:"raw/血液黏度",name:"血液黏度",unit:"mPa",value:"1"});
    }
    const reports = [{id:1,day:"2026-01-01",sex:"female",metrics}];
    const responses = {"POST /api/auth/token":{token:"fixture",admin}, "GET /api/archive":{member:"member",admin,reports,providers:["DeepSeek"]},
      "GET /api/import/pending":{sources:[]}, "GET /api/analysis/history":{entries:[],hasMore:false,total:0},
      "GET /api/standards":{standards}, "GET /api/admin/accounts":{accounts:[]}, "DELETE /api/auth/token":{}, "GET /api/report":{day:"2026-01-01",rows:[]}};
    const suggestions = [], saves = [];
    let failedSave = false, failSuggestion = true, archiveCalls = 0;
    await page.route("**/api/**",async route => {
      const req = route.request(), key = req.method()+" "+new URL(req.url()).pathname;
      if (key === "GET /api/archive") archiveCalls++;
      if (key === "POST /api/standards/suggest") {
        const body=req.postDataJSON(); suggestions.push(body);
        if (quota) return route.fulfill({status:429,contentType:"text/plain",body:"额度已用尽"});
        if (body.name === "待建议一" && failSuggestion) {failSuggestion=false;return route.fulfill({status:503,contentType:"text/plain",body:"模型暂不可用"});}
        return route.fulfill({json:{code:"",group:"合成分组",name:"新建"+body.name,sexScope:"all",keyword:body.name}});
      }
      if (key === "POST /api/admin/standards") {
        const body=req.postDataJSON(); saves.push(body);
        if (options.gate && saves.length === 1) { options.started(); await options.gate; }
        if (body.name === "PR间期" && !failedSave) {failedSave=true;return route.fulfill({status:503,contentType:"text/plain",body:"保存失败"});}
        if (!body.code && !standards.some(item => item.group === body.group && item.name === body.name))
          standards.push({...body,code:"custom/" + body.name});
        if (body.code && Object.hasOwn(body,"isPrivate")) standards.find(item => item.code === body.code).isPrivate = body.isPrivate;
        await route.fulfill({json:{standards}});
        if (options.completed && saves.length === 1) options.completed();
        return;
      }
      return Object.hasOwn(responses,key) ? route.fulfill({json:responses[key]}) : route.fulfill({status:404,body:"unexpected fixture request"});
    });
    await page.goto(url + "/desktop.html");
    await page.getByLabel("账号",{exact:true}).fill("member");
    await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
    await page.getByRole("button",{name:"登录",exact:true}).click();
    await page.getByRole("button",{name:"指标标准库",exact:true}).click();
    await page.getByRole("heading",{name:"指标标准库"}).waitFor();
    return {suggestions,saves,archiveCalls:()=>archiveCalls};
  }
  it("仅管理员可见，且普通成员无法进入",async () => {
    const page=await browser.newPage(); try {await setup(page,false); assert.equal(await page.getByRole("button",{name:"批量归类",exact:true}).count(),0);}
    finally {await page.close();}
  });
  it("管理员展开私密标准后可审核并取消隐私标记",async () => {
    const page = await browser.newPage();
    try {
      const {saves} = await setup(page,true,false,{privateTag:true});
      const tag = page.getByText("合成隐私标签",{exact:true});
      assert.equal(await tag.count(),0);
      await page.getByRole("button",{name:"展开隐私标签",exact:true}).click();
      await tag.waitFor();
      await page.locator(".standard-row").filter({has:tag}).getByRole("button").click();
      await page.getByLabel("隐私标签（默认折叠）").uncheck();
      await page.getByRole("button",{name:"确认保存到标准库"}).click();
      await tag.waitFor();
      assert.ok(saves.some(row => row.code === "private" && row.isPrivate === false));
      assert.equal(await page.getByRole("button",{name:"展开隐私标签",exact:true}).count(),0);
    } finally {await page.close();}
  });
  it("分组预览、本地建议全选、AI 同意与失败重试、逐项保存",async () => {
    const page=await browser.newPage();
    try {
      const {suggestions,saves,archiveCalls}=await setup(page,true);
      await page.getByRole("button",{name:"批量归类",exact:true}).click();
      const row = (name,unit) => page.locator(".batch-row").filter({has:page.getByRole("heading",{name:new RegExp("^"+name+" · "+unit.replace(/[.*+?^${}()|[\]\\]/g,"\\$&"))})});
      await row("PR间期","ms").getByText("本地建议，请核对后勾选").waitFor();
      const ai=page.getByRole("button",{name:/AI 推荐余项/});
      assert.equal(await ai.isDisabled(),true);
      await page.getByRole("button",{name:"选择全部可采用建议"}).click();
      assert.equal(await row("PR间期","ms").getByRole("checkbox",{name:/^确认归类/}).isChecked(),true);
      assert.equal(await row("空腹血葡萄糖","mmol/L").getByRole("checkbox",{name:/^确认归类/}).isChecked(),true);
      assert.equal(await row("同名项目","mg/L").getByRole("checkbox",{name:/^确认归类/}).isChecked(),false);
      assert.equal(await row("同名项目","mmol/L").getByRole("checkbox",{name:/^确认归类/}).isChecked(),false);
      await page.getByRole("checkbox",{name:/同意将余项/}).check();
      await ai.click();
      await row("待建议一","mg/L").getByText("模型暂不可用").waitFor();
      await row("待建议二","mg/L").getByText("AI 建议，请核对后勾选").waitFor();
      assert.equal(suggestions.length,4);
      assert.equal(await row("待建议二","mg/L").getByRole("checkbox",{name:/^确认归类/}).isChecked(),false);
      await ai.click();
      await row("待建议一","mg/L").getByText("AI 建议，请核对后勾选").waitFor();
      assert.equal(suggestions.length,5);
      const beforeSave = archiveCalls();
      await page.getByRole("button",{name:/确认保存所选项目/}).click();
      await page.getByText("已保存 1 项，失败 1 项",{exact:false}).waitFor();
      assert.equal(archiveCalls(),beforeSave+1,"整个批次只刷新一次档案");
      assert.equal(saves.length,2);
      assert.deepEqual(saves[0],{code:"fpg",keywords:["空腹血葡萄糖"],removeKeywords:[]});
      assert.equal(saves[1].name,"PR间期");
      await page.getByRole("button",{name:/确认保存所选项目/}).click();
      await page.getByText("已保存 1 项，失败 0 项",{exact:false}).waitFor();
      assert.equal(saves.length,3);
      await row("待建议二","mg/L").getByRole("checkbox",{name:/^确认归类/}).check();
      await page.getByRole("button",{name:/确认保存所选项目/}).click();
      await page.getByText("已保存 1 项，失败 0 项",{exact:false}).waitFor();
      assert.equal(saves[3].name,"新建待建议二");
    } finally {await page.close();}
  });
  it("额度耗尽停止后续请求且同名不同目标不可提交",async () => {
    const page=await browser.newPage();
    try {
      const {suggestions,saves}=await setup(page,true,true);
      await page.getByRole("button",{name:"批量归类",exact:true}).click();
      await page.getByRole("checkbox",{name:/同意将余项/}).check();
      await page.getByRole("button",{name:/AI 推荐余项/}).click();
      await page.getByText(/模型额度或登录状态不可用/).waitFor();
      assert.equal(suggestions.length,1);
      const first=page.locator(".batch-row").filter({has:page.getByRole("heading",{name:"同名项目 · mg/L · 女 · 1 次"})});
      const second=page.locator(".batch-row").filter({has:page.getByRole("heading",{name:"同名项目 · mmol/L · 女 · 1 次"})});
      await first.getByRole("combobox").first().selectOption("fpg");
      await first.getByRole("checkbox",{name:/^确认归类/}).check();
      await second.getByRole("combobox").first().selectOption("#new");
      await second.getByLabel("大分组 同名项目 mmol/L").fill("合成分组");
      await second.getByLabel("标准名称 同名项目 mmol/L").fill("不同标准");
      await second.getByRole("checkbox",{name:/^确认归类/}).check();
      await page.getByText(/同名项目不能分别归入不同标准/).waitFor();
      assert.equal(await page.getByRole("button",{name:/确认保存所选项目/}).isDisabled(),true);
      assert.equal(saves.length,0);
    } finally {await page.close();}
  });

  it("单位大小写不同不自动采用",async () => {
    const page=await browser.newPage();
    try {
      await setup(page,true,false,{units:true});
      await page.getByRole("button",{name:"批量归类",exact:true}).click();
      const row=page.locator(".batch-row").filter({has:page.getByRole("heading",{name:"血液黏度 · mPa · 女 · 1 次"})});
      await row.getByText("待人工选择").waitFor();
      await page.getByRole("button",{name:"选择全部可采用建议"}).click();
      assert.equal(await row.getByRole("checkbox",{name:/^确认归类/}).isChecked(),false);
    } finally {await page.close();}
  });
  it("保存期间退出账号不会继续提交剩余项目",async () => {
    const page=await browser.newPage();
    let release, started, completed;
    const finished=new Promise(resolve=>{completed=resolve;});
    const gate=new Promise(resolve=>{release=resolve;});
    const began=new Promise(resolve=>{started=resolve;});
    try {
      const {saves}=await setup(page,true,false,{gate,started,completed});
      await page.getByRole("button",{name:"批量归类",exact:true}).click();
      await page.getByRole("button",{name:"选择全部可采用建议"}).click();
      await page.getByRole("button",{name:/确认保存所选项目/}).click();
      await began;
      await page.locator("details.account-menu summary").click();
      await page.getByRole("button",{name:"退出",exact:true}).click();
      await page.getByRole("button",{name:"登录",exact:true}).waitFor();
      release();
      await finished;
      await page.getByLabel("账号",{exact:true}).fill("other");
      await page.getByLabel("密码",{exact:true}).fill("fixturepassword");
      await page.getByRole("button",{name:"登录",exact:true}).click();
      await page.getByRole("heading",{name:"健康体检报告"}).waitFor();
      assert.equal(saves.length,1,"账号退出后不能继续提交其他条目");
    } finally {release();await page.close();}
  });

});
