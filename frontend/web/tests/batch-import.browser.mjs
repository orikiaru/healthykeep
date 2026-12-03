import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";
import { test } from "node:test";
import { preview } from "vite";
import { PDFDocument } from "pdf-lib";
const require = createRequire(import.meta.url);

test("多 PDF 分别识别、失败重试并保留来源和页码", async () => {
  const { chromium } = require("playwright");
  const server = await preview({root:fileURLToPath(new URL("../", import.meta.url)), configFile:false, logLevel:"error", preview:{host:"127.0.0.1",port:0}});
  const browser = await chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined});
  const page = await browser.newPage();
  const uploads = [], calls = [], saves = [], thumbnails = new Map(), requestedPages = [], pageUploads = [];
  const small = await PDFDocument.create(); small.addPage([200,200]);
  const smallBytes = Buffer.from(await small.save());
  const png = await page.evaluate(() => {
    const canvas=document.createElement("canvas"); canvas.width=600; canvas.height=600;
    const ctx=canvas.getContext("2d"), image=ctx.createImageData(600,600);
    let n=12345; for(let i=0;i<image.data.length;i+=4) { n=(n*1664525+1013904223)>>>0; image.data[i]=n>>>24; image.data[i+1]=n>>>16; image.data[i+2]=n>>>8; image.data[i+3]=255; }
    ctx.putImageData(image,0,0); return canvas.toDataURL("image/png").split(",")[1];
  });
  const large = await PDFDocument.create(); const image = await large.embedPng(Buffer.from(png,"base64"));
  large.addPage([600,600]).drawImage(image,{x:0,y:0,width:600,height:600});
  large.getPage(0).drawText("Synthetic first page for a local preview");
  large.addPage().drawText("Synthetic second page for a local preview");
  const largeBytes = Buffer.from(await large.save()); assert.ok(largeBytes.length > 102400);
  let modelActive = false; const modelBodies = new Map();
  const drafts = new Map();
  try {
    await page.route("**/api/**", async route => {
      if (new URL(route.request().url()).pathname === "/api/report/source/match") return route.fulfill({json:{sourceId:0}});
      const req = route.request(), u = new URL(req.url()), path = u.pathname;
      if (path === "/api/auth/token") return route.fulfill({json:{token:"fixture",admin:false}});
      if (path === "/api/archive") return route.fulfill({json:{member:"fixture",admin:false,reports:[],providers:["DeepSeek"],documentProviders:["DeepSeek"]}});
      if (path === "/api/analysis/history") return route.fulfill({json:{entries:[],hasMore:false}});
      if (path === "/api/import/pending") {
        const id = Number(u.searchParams.get("id"));
        if (id && !drafts.has(id)) return route.fulfill({status:404,body:"未找到草稿"});
        return route.fulfill({json:id ? drafts.get(id) : {sources:[...drafts.keys()].map(id => ({id,name:id === 1 ? "a.pdf" : "b.pdf",mimeType:"application/pdf"}))}});
      }
      if (path === "/api/report/source" && req.method() === "POST") {
        const name = u.searchParams.get("name"), id = name === "a.pdf" ? 1 : 2;
        uploads.push({name, body:req.postDataBuffer(), pages:u.searchParams.get("pages")});
        return route.fulfill({json:{sourceId:id,hasThumbnail:thumbnails.has(id)}});
      }
      if (path === "/api/report/source/thumbnail") {
        const id = Number(u.searchParams.get("id"));
        if (req.method() === "PUT") {
          const bytes = req.postDataBuffer();
          assert.equal(req.headers()["content-type"],"image/jpeg");
          assert.equal(bytes.readUInt16BE(0),0xffd8);
          assert.ok(bytes.length <= 100 * 1024);
          thumbnails.set(id,bytes);
          return route.fulfill({json:{saved:true}});
        }
        return route.fulfill({contentType:"image/jpeg",body:thumbnails.get(id)});
      }
      if (path === "/api/report/source" && req.method() === "PUT" && u.searchParams.has("page")) {
        pageUploads.push({id:Number(u.searchParams.get("id")),page:Number(u.searchParams.get("page")),bytes:req.postDataBuffer()});
        return route.fulfill({json:{saved:true}});
      }
      if (path === "/api/report/source" && u.searchParams.has("page")) {
        requestedPages.push([Number(u.searchParams.get("id")), Number(u.searchParams.get("page"))]);
        return route.fulfill({contentType:"application/pdf",body:smallBytes});
      }
      if (path === "/api/import/draft") {
        const id = Number(u.searchParams.get("id")); calls.push(id);
        assert.equal(u.searchParams.get("consent"), "true");
        assert.equal(modelActive, false, "服务端未返回并发上限时，客户端一次只提交一份");
        modelActive = true;
        modelBodies.set(id, req.postDataBuffer());
        if (calls.filter(value => value === id).length === 1) {
          modelActive = false;
          if (id === 1) return route.fulfill({status:503,headers:{"Retry-After":"1","X-HealthyKeep-Import-Busy":"1"},body:"正在等待名额"});
          return route.fulfill({status:429,headers:{"Retry-After":"1"},body:"模拟额度耗尽"});
        }
        const draft = {day:"2023-11-26",sex:"unknown",attempts:2,metrics:[{name:id === 1 ? "甲指标" : "乙指标",value:String(id),unit:"",reference:"",sourcePage:id}]};
        drafts.set(id,draft);
        await route.fulfill({json:draft}); modelActive = false; return;
      }
      if (path === "/api/reports/preview") {
        const [row] = req.postDataJSON().metrics;
        assert.equal(row.sourcePage,row.sourceId);
        return route.fulfill({json:{added:0,updated:0,ignored:0,conflicts:[{
          name:row.name,reason:"合成指标需要核对",incoming:row,saved:{value:"17",unit:"",reference:"",sourcePage:1},
        }]}});
      }
      if (path === "/api/reports" && req.method() === "POST") { saves.push(req.postDataJSON()); return route.fulfill({json:{added:1,updated:0,ignored:0}}); }
      return route.fulfill({status:404,body:"Unexpected " + req.method() + " " + path});
    });
    await page.goto(`http://127.0.0.1:${server.httpServer.address().port}/desktop.html`);
    await page.getByLabel("账号",{exact:true}).fill("fixture");
    await page.getByLabel("密码",{exact:true}).fill("password");
    await page.getByRole("button",{name:"登录",exact:true}).click();
    await page.getByRole("button",{name:"照片 / PDF 识别录入"}).click();
    await page.locator('#importer input[type=file]').setInputFiles([
      {name:"a.pdf",mimeType:"application/pdf",buffer:smallBytes},
      {name:"b.pdf",mimeType:"application/pdf",buffer:largeBytes},
    ]);
    const panel = page.locator('.batch-import');
    await panel.getByRole("button",{name:"查看原件"}).first().click();
    await page.getByLabel("PDF 第 1 页",{exact:true}).waitFor();
    await page.goBack();
    await page.locator("dialog.source-viewer").waitFor({state:"detached"});
    assert.equal(await panel.locator(".batch-row").count(),2);
    assert.equal(uploads.length,0);
    await panel.getByLabel(/同意将所选文件发送给/).check();
    await panel.getByRole("button",{name:"开始批量识别"}).click();
    const a = panel.locator('.batch-row').filter({hasText:"a.pdf"}), b = panel.locator('.batch-row').filter({hasText:"b.pdf"});
    await a.getByText("正在等待可用识别名额…").waitFor();
    await a.getByText("识别完成，待确认").waitFor();
    await b.getByText("模拟额度耗尽",{exact:false}).waitFor();
    assert.equal(calls.filter(x=>x===2).length,1);
    await b.getByRole("button",{name:"重试此文件"}).click();
    await b.getByText("识别完成，待确认").waitFor();
    uploads.sort((x,y) => x.name.localeCompare(y.name));
    assert.equal(uploads[0].name,"a.pdf"); assert.deepEqual(uploads[0].body,smallBytes);
    assert.equal(uploads[1].name,"b.pdf"); assert.deepEqual(uploads[1].body,largeBytes);
    assert.equal(modelBodies.get(1),null); assert.ok(modelBodies.get(2).length < largeBytes.length);
    assert.equal((await PDFDocument.load(modelBodies.get(2))).getPageCount(),2);
    assert.equal(thumbnails.size,2);
    assert.equal(uploads[0].pages,"1"); assert.equal(uploads[1].pages,"2");
    assert.deepEqual(pageUploads.map(({id,page}) => [id,page]), [[1,1],[2,1],[2,2]]);
    assert.deepEqual(pageUploads[0].bytes,smallBytes);
    for (const item of pageUploads) assert.equal((await PDFDocument.load(item.bytes)).getPageCount(),1);
    const stagedPages = pageUploads.filter(item => item.id === 2);
    for (let index=0; index<2; index++) {
      const originalPage = (await PDFDocument.load(largeBytes)).getPage(index);
      const uploadedPage = (await PDFDocument.load(stagedPages[index].bytes)).getPage(0);
      assert.deepEqual(uploadedPage.getSize(), originalPage.getSize());
    }
    assert.equal(uploads.length,2,"等待名额和手动重试都应复用先前上传的原件");
    assert.equal(calls.filter(x=>x===1).length,2); assert.equal(calls.filter(x=>x===2).length,2);
    await b.getByRole("button",{name:"核对表单"}).click();
    await page.locator("#editor .source-thumbnail img").waitFor();
    await page.getByText("合成指标需要核对",{exact:true}).waitFor();
    await page.getByText("已有：17 · 第 1 页",{exact:true}).waitFor();
    await page.getByText("本次：2 · 第 2 页",{exact:true}).waitFor();
    assert.equal(saves.length,0);
    await page.getByRole("button",{name:"查看来源原件：b.pdf"}).click();
    await page.getByLabel("PDF 第 2 页",{exact:true}).waitFor();
    assert.deepEqual(requestedPages,[[2,2]]);
    await page.getByRole("button",{name:"关闭",exact:true}).click();
    await page.locator("#editor").getByRole("button",{name:"返回批量导入"}).click();
    await b.getByText("识别完成，待确认").waitFor();
    await b.getByRole("button",{name:"核对表单"}).click();
    assert.equal(await page.locator('#editor input[placeholder]').first().inputValue(),"乙指标");
    await page.getByRole("button",{name:"保存报告"}).click();
    await b.getByText("已处理").waitFor();
    assert.equal(await b.getByRole("button",{name:"核对表单"}).count(),0);
    assert.equal(saves[0].metrics[0].sourceId,2); assert.equal(saves[0].metrics[0].sourcePage,2);
    assert.deepEqual(saves[0].confirmDraftIds,[2]);
    await a.getByRole("button",{name:"核对表单"}).click();
    await page.getByRole("button",{name:"保存报告"}).click();
    await a.getByText("已处理").waitFor();
    assert.equal(saves[1].metrics[0].sourceId,1); assert.equal(saves[1].metrics[0].sourcePage,1);
    assert.deepEqual(saves[1].confirmDraftIds,[1]);
    await panel.getByRole("button",{name:"返回档案"}).click();
    await page.getByRole("button",{name:"照片 / PDF 识别录入"}).click();
    await page.locator('#importer input[type=file]').setInputFiles({name:"b.pdf",mimeType:"application/pdf",buffer:largeBytes});
    await page.getByRole("button",{name:"读取本机文字以核对"}).click();
    await page.waitForFunction(() => document.querySelector("#importer textarea")?.value.includes("Synthetic second page"));
    await page.getByLabel("同意将所选文件发送给模型").check();
    await page.getByRole("button",{name:"开始识别"}).click();
    await page.locator("#editor").waitFor();
    assert.deepEqual(uploads.at(-1).body, largeBytes);
    assert.equal(calls.length,5);
    const singleBody = modelBodies.get(2);
    assert.ok(singleBody && singleBody.length < largeBytes.length);
    assert.equal((await PDFDocument.load(singleBody)).getPageCount(),2);
  } finally { await page.close(); await browser.close(); await server.close(); }
});

test("未配置 PDF 线路仍可在本机核对整批原件", async () => {
  const { chromium } = require("playwright");
  const server = await preview({root:fileURLToPath(new URL("../",import.meta.url)),configFile:false,logLevel:"error",preview:{host:"127.0.0.1",port:0}});
  const browser = await chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined});
  const page = await browser.newPage();
  const writes = [];
  try {
    await page.route("**/api/**", route => {
      if (new URL(route.request().url()).pathname === "/api/report/source/match") return route.fulfill({json:{sourceId:0}});
      const request = route.request(), path = new URL(request.url()).pathname;
      if (path === "/api/auth/token") return route.fulfill({json:{token:"fixture",admin:false}});
      if (request.method() !== "GET") writes.push(path);
      if (path === "/api/archive") return route.fulfill({json:{member:"fixture",reports:[],providers:["仅文字"],documentProviders:[]}});
      if (path === "/api/import/pending") return route.fulfill({json:{sources:[]}});
      if (path === "/api/analysis/history") return route.fulfill({json:{entries:[],total:0}});
      return route.fulfill({status:404,body:"unexpected"});
    });
    await page.goto(`http://127.0.0.1:${server.httpServer.address().port}/desktop.html`);
    await page.getByLabel("账号",{exact:true}).fill("fixture");
    await page.getByLabel("密码",{exact:true}).fill("password");
    await page.getByRole("button",{name:"登录",exact:true}).click();
    await page.getByRole("button",{name:"照片 / PDF 识别录入"}).click();
    const pdf = await PDFDocument.create();
    pdf.addPage().drawText("Synthetic preview");
    const bytes = Buffer.from(await pdf.save());
    await page.locator('#importer input[type=file]').setInputFiles(["first.pdf","second.pdf"].map(name => ({
      name, mimeType:"application/pdf", buffer:bytes,
    })));
    const batch = page.locator(".batch-import");
    await batch.getByText("当前可在本机查看原件。",{exact:false}).waitFor();
    assert.equal(await batch.getByRole("button",{name:"开始批量识别"}).isDisabled(),true);
    await batch.getByRole("button",{name:"查看原件"}).nth(1).click();
    await page.getByRole("dialog",{name:"second.pdf"}).getByLabel("PDF 第 1 页",{exact:true}).waitFor();
    await page.goBack();
    await page.locator("dialog.source-viewer").waitFor({state:"detached"});
    assert.equal(await batch.locator(".batch-row").count(),2);
    await batch.getByRole("button",{name:"返回档案"}).click();
    await page.getByRole("button",{name:"照片 / PDF 识别录入"}).waitFor();
    assert.deepEqual(writes,[]);
  } finally { await page.close(); await browser.close(); await server.close(); }
});

test("照片和 PDF 混合排队，三个名额自动补齐，离开后停止排队", async () => {
  const { chromium } = require("playwright");
  const server = await preview({root:fileURLToPath(new URL("../", import.meta.url)),configFile:false,logLevel:"error",preview:{host:"127.0.0.1",port:0}});
  const browser = await chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined});
  const page = await browser.newPage();
  const uploads = [], recognitions = [], releases = new Map();
  let running = 0, peak = 0;
  try {
    await page.route("**/api/**", async route => {
      if (new URL(route.request().url()).pathname === "/api/report/source/match") return route.fulfill({json:{sourceId:0}});
      const req=route.request(), path=new URL(req.url()).pathname;
      if (path === "/api/auth/token") return route.fulfill({json:{token:"fixture",admin:false}});
      if (path === "/api/archive") return route.fulfill({json:{member:"fixture",admin:false,reports:[],providers:["DeepSeek","PhotoOnly","PdfOnly"],documentProviders:["DeepSeek"],imageProviders:["DeepSeek","PhotoOnly"],pdfProviders:["DeepSeek","PdfOnly"],importConcurrency:3}});
      if (path === "/api/import/pending") return route.fulfill({json:{sources:[]}});
      if (path === "/api/analysis/history") return route.fulfill({json:{entries:[],hasMore:false}});
      if (path === "/api/report/source" && req.method() === "PUT") return route.fulfill({json:{saved:true}});
      if (path === "/api/report/source") {
        const id = Number.parseInt(new URL(req.url()).searchParams.get("name"),10);
        uploads.push(id);
        return route.fulfill({json:{sourceId:id,hasThumbnail:true}});
      }
      if (path === "/api/import/draft") {
        const id = Number(new URL(req.url()).searchParams.get("id"));
        recognitions.push(id);
        peak = Math.max(peak,++running);
        await new Promise(resolve => releases.set(id,resolve));
        --running;
        return route.fulfill({json:{metrics:[{name:"合成指标",value:"1"}]}}).catch(()=>{});
      }
      return route.fulfill({status:404,body:"unexpected"});
    });
    await page.goto(`http://127.0.0.1:${server.httpServer.address().port}/desktop.html`);
    await page.getByLabel("账号",{exact:true}).fill("fixture"); await page.getByLabel("密码",{exact:true}).fill("password");
    await page.getByRole("button",{name:"登录",exact:true}).click(); await page.getByRole("button",{name:"照片 / PDF 识别录入"}).click();
    const pdf = await PDFDocument.create(); pdf.addPage();
    const bytes = Buffer.from(await pdf.save());
    const photo = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jXKkAAAAASUVORK5CYII=', 'base64');
    await page.locator('#importer input[type=file]').setInputFiles({name:'1.png',mimeType:'image/png',buffer:photo});
    await page.getByLabel('文件用途').selectOption('imaging');
    assert.deepEqual(await page.locator('#importer select').filter({has:page.locator('option[value="DeepSeek"]')}).locator('option').evaluateAll(options => options.map(option => option.value)),["DeepSeek","PhotoOnly"]);
    await page.getByLabel('追加照片或 PDF').setInputFiles({name:'2.pdf',mimeType:'application/pdf',buffer:bytes});
    assert.equal(await page.locator('.batch-row').first().getByRole('checkbox').isChecked(), true);
    assert.deepEqual(await page.locator('.batch-import select').filter({has:page.locator('option[value="DeepSeek"]')}).locator('option').evaluateAll(options => options.map(option => option.value)),["DeepSeek"]);
    await page.locator('.batch-import input[type=file]').setInputFiles([
      {name:'3.png',mimeType:'image/png',buffer:photo}, {name:'4.pdf',mimeType:'application/pdf',buffer:bytes},
      {name:'5.pdf',mimeType:'application/pdf',buffer:bytes},
    ]);
    const panel=page.locator('.batch-import'); await panel.getByLabel(/同意将所选文件发送给/).check();
    const started = id => page.waitForRequest(req => new URL(req.url()).pathname === "/api/import/draft" && new URL(req.url()).searchParams.get("id") === String(id));
    const first = Promise.all([1,2,3].map(started));
    await panel.getByRole("button",{name:"开始批量识别"}).click();
    await first;
    await panel.getByText("等待开始",{exact:true}).nth(1).waitFor();
    assert.deepEqual(uploads.slice().sort(),[1,2,3]);
    const fourth = started(4);
    releases.get(2)();
    await fourth;
    await panel.getByText("识别完成，待确认",{exact:true}).waitFor();
    assert.equal(peak,3);
    await panel.getByRole("button",{name:"返回档案"}).click();
    for (const release of releases.values()) release();
    await page.getByRole("button",{name:"照片 / PDF 识别录入"}).waitFor();
    assert.deepEqual(uploads.sort(),[1,2,3,4]);
    assert.deepEqual(recognitions.sort(),[1,2,3,4]);
  } finally { for (const release of releases.values()) release(); await page.close(); await browser.close(); await server.close(); }
});

test("流中断后先恢复草稿，删除一份后保留另一份", async () => {
  const { chromium } = require("playwright");
  const server = await preview({root:fileURLToPath(new URL("../",import.meta.url)),configFile:false,logLevel:"error",preview:{host:"127.0.0.1",port:0}});
  const browser = await chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined});
  const page = await browser.newPage();
  const draft = id => ({day:"2023-11-26",sex:"unknown",metrics:[{name:`指标${id}`,value:"1",sourcePage:id}]});
  let recognitionCalls=0, pendingChecks=0, deletions=[];
  try {
    await page.route("**/api/**", async route => {
      if (new URL(route.request().url()).pathname === "/api/report/source/match") return route.fulfill({json:{sourceId:0}});
      const req=route.request(), u=new URL(req.url()), path=u.pathname;
      if(path==="/api/auth/token") return route.fulfill({json:{token:"fixture",admin:false}});
      if(path==="/api/archive") return route.fulfill({json:{member:"fixture",reports:[],providers:["DeepSeek"],documentProviders:["DeepSeek"]}});
      if(path==="/api/analysis/history") return route.fulfill({json:{entries:[],hasMore:false}});
      if(path==="/api/report/source" && req.method()==="POST") return route.fulfill({json:{sourceId:u.searchParams.get("name")==="a.pdf"?1:2,hasThumbnail:true}});
      if(path==="/api/report/source" && req.method()==="PUT") return route.fulfill({json:{saved:true}});
      if(path==="/api/import/pending" && req.method()==="DELETE") { deletions.push(req.postDataJSON()); return route.fulfill({json:{}}); }
      if(path==="/api/import/pending" && u.searchParams.has("id")) { pendingChecks++; return route.fulfill({json:draft(Number(u.searchParams.get("id")))}); }
      if(path==="/api/import/pending") return route.fulfill({json:{sources:[]}});
      if(path==="/api/import/draft") { recognitionCalls++; const id=Number(u.searchParams.get("id")); if(id===1) return route.fulfill({status:502,body:"流中断"}); return route.fulfill({json:draft(id)}); }
      return route.fulfill({status:404,body:"unexpected"});
    });
    await page.goto(`http://127.0.0.1:${server.httpServer.address().port}/desktop.html`);
    await page.getByLabel("账号",{exact:true}).fill("fixture"); await page.getByLabel("密码",{exact:true}).fill("password");
    await page.getByRole("button",{name:"登录",exact:true}).click(); await page.getByRole("button",{name:"照片 / PDF 识别录入"}).click();
    const pdf=await PDFDocument.create(); pdf.addPage(); const bytes=Buffer.from(await pdf.save());
    await page.locator('#importer input[type=file]').setInputFiles(["a.pdf","b.pdf"].map(name=>({name,mimeType:"application/pdf",buffer:bytes})));
    const panel=page.locator('.batch-import'), a=panel.locator('.batch-row').filter({hasText:"a.pdf"}), b=panel.locator('.batch-row').filter({hasText:"b.pdf"});
    await panel.getByLabel(/同意将所选文件发送给/).check(); await panel.getByRole("button",{name:"开始批量识别"}).click();
    await a.getByText("流中断",{exact:false}).waitFor(); await b.getByText("识别完成，待确认").waitFor();
    await b.getByRole("button",{name:"核对表单"}).click(); await page.locator('#editor').getByRole("button",{name:"取消",exact:true}).click();
    await a.getByRole("button",{name:"重试此文件"}).click(); await a.getByText("识别完成，待确认").waitFor();
    assert.equal(recognitionCalls,2); assert.equal(pendingChecks,1);
    await a.getByRole("button",{name:"核对表单"}).click();
    page.once("dialog", dialog => dialog.accept());
    await page.getByRole("button",{name:"删除整份表单"}).click();
    await a.getByText("已处理").waitFor(); assert.equal(await a.getByRole("button",{name:"核对表单"}).count(),0);
    assert.equal(await b.getByRole("button",{name:"核对表单"}).count(),1);
    assert.deepEqual(deletions,[{sourceIds:[1]}]);
  } finally { await page.close(); await browser.close(); await server.close(); }
});


test("分页上传失败清理暂存且同批其他文件继续", async () => {
  const {chromium} = require("playwright");
  const server = await preview({root:fileURLToPath(new URL("../",import.meta.url)),configFile:false,logLevel:"error",preview:{host:"127.0.0.1",port:0}});
  const browser = await chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined});
  const page = await browser.newPage(), deleted = [], recognized = [], pageWrites = [];
  try {
    await page.route("**/api/**", route => {
      if (new URL(route.request().url()).pathname === "/api/report/source/match") return route.fulfill({json:{sourceId:0}});
      const req = route.request(), u = new URL(req.url()), path = u.pathname;
      if (path === "/api/auth/token") return route.fulfill({json:{token:"fixture"}});
      if (path === "/api/archive") return route.fulfill({json:{member:"fixture",reports:[],providers:["GPT"],documentProviders:["GPT"],importConcurrency:1}});
      if (path === "/api/import/pending") return route.fulfill({json:{sources:[]}});
      if (path === "/api/analysis/history") return route.fulfill({json:{entries:[],total:0}});
      if (path === "/api/report/source" && req.method() === "POST") return route.fulfill({json:{sourceId:u.searchParams.get("name") === "bad.pdf" ? 71 : 72,hasThumbnail:true}});
      if (path === "/api/report/source" && req.method() === "PUT") {
        const id = Number(u.searchParams.get("id")); pageWrites.push(id);
        return id === 71 ? route.fulfill({status:503,body:"模拟分页失败"}) : route.fulfill({json:{saved:true}});
      }
      if (path === "/api/report/source" && req.method() === "DELETE") { deleted.push(Number(u.searchParams.get("id"))); return route.fulfill({json:{deleted:true}}); }
      if (path === "/api/import/draft") { recognized.push(Number(u.searchParams.get("id"))); return route.fulfill({json:{day:"2024-01-01",metrics:[{name:"合成指标",value:"1"}]}}); }
      return route.fulfill({status:404,body:"unexpected"});
    });
    await page.goto(`http://127.0.0.1:${server.httpServer.address().port}/desktop.html`);
    await page.getByLabel("账号",{exact:true}).fill("fixture"); await page.getByLabel("密码",{exact:true}).fill("password");
    await page.getByRole("button",{name:"登录",exact:true}).click(); await page.getByRole("button",{name:"照片 / PDF 识别录入"}).click();
    const pdf = await PDFDocument.create(); pdf.addPage(); pdf.addPage(); const bytes = Buffer.from(await pdf.save());
    await page.locator('#importer input[type=file]').setInputFiles(["bad.pdf","ok.pdf"].map(name => ({name,mimeType:"application/pdf",buffer:bytes})));
    const panel = page.locator('.batch-import');
    await panel.getByLabel(/同意将所选文件发送给/).check(); await panel.getByRole("button",{name:"开始批量识别"}).click();
    await panel.locator('.batch-row').filter({hasText:"bad.pdf"}).getByText("模拟分页失败",{exact:false}).waitFor();
    await panel.locator('.batch-row').filter({hasText:"ok.pdf"}).getByText("识别完成，待确认").waitFor();
    assert.deepEqual(deleted,[71]); assert.deepEqual(recognized,[72]); assert.deepEqual(pageWrites,[71,72,72]);
  } finally { await page.close(); await browser.close(); await server.close(); }
});

test("同一 PDF 可跳过或再次导入，复用时不用上传原件和分页", async () => {
  const document = await PDFDocument.create()
  document.addPage()
  const bytes = Buffer.from(await document.save())
  const hash = createHash("sha256").update(bytes).digest("hex")
  const server = await preview({root:fileURLToPath(new URL("../", import.meta.url)), configFile:false, logLevel:"error", preview:{host:"127.0.0.1",port:0}})
  const {chromium} = require("playwright")
  const browser = await chromium.launch({channel:process.env.HK_BROWSER_CHANNEL || undefined})
  const page = await browser.newPage()
  let prompts = 0, reuses = 0, recognitions = 0
  const writes = []
  try {
    await page.route("**/api/**", route => {
      const req = route.request(), url = new URL(req.url())
      switch (url.pathname) {
        case "/api/auth/token": return route.fulfill({json:{token:"fixture",admin:false}})
        case "/api/archive": return route.fulfill({json:{member:"fixture",reports:[],providers:["GPT"],documentProviders:["GPT"]}})
        case "/api/import/pending": return route.fulfill({json:{sources:[]}})
        case "/api/analysis/history": return route.fulfill({json:{entries:[]}})
        case "/api/report/source/match":
          assert.equal(url.searchParams.get("sha256"),hash)
          return route.fulfill({json:{sourceId:10,hasThumbnail:false}})
        case "/api/report/source/reuse":
          assert.equal(url.searchParams.get("id"),"10")
          assert.equal(req.method(),"POST")
          assert.equal(url.searchParams.get("sha256"),hash)
          assert.equal(req.postDataBuffer(),null)
          reuses++
          return route.fulfill({json:{sourceId:11,hasThumbnail:false}})
        case "/api/import/draft":
          assert.equal(url.searchParams.get("id"),"11")
          recognitions++
          return route.fulfill({json:{attempts:2,day:"2025-01-01",metrics:[{name:"合成指标",value:"1"}]}})
        default: writes.push(url.pathname); return route.fulfill({status:404,body:"Unexpected request"})
      }
    })
    page.on("dialog", async dialog => {
      assert.match(dialog.message(),/相同 PDF/)
      if (++prompts === 1) await dialog.dismiss()
      else await dialog.accept()
    })
    await page.goto('http://127.0.0.1:' + server.httpServer.address().port + '/desktop.html')
    await page.getByLabel("账号",{exact:true}).fill("fixture")
    await page.getByLabel("密码",{exact:true}).fill("password")
    await page.getByRole("button",{name:"登录",exact:true}).click()
    await page.getByRole("button",{name:"照片 / PDF 识别录入"}).click()
    await page.locator('#importer input[type=file]').setInputFiles(["a.pdf","别名.pdf"].map(name=>({name,mimeType:"application/pdf",buffer:bytes})))
    await page.getByLabel(/同意将所选文件发送给/).check()
    await page.getByRole("button",{name:"开始批量识别"}).click()
    await page.getByText("已跳过重复 PDF",{exact:true}).waitFor()
    await page.getByText("识别完成，待确认",{exact:true}).waitFor()
    assert.deepEqual([prompts,reuses,recognitions],[2,1,1])
    assert.deepEqual(writes,[])
  } finally {
    await browser.close()
    await server.httpServer.close()
  }
})
