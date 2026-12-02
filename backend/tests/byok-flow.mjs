import assert from "node:assert/strict";
import {createCipheriv, randomBytes} from "node:crypto";
import {readFileSync} from "node:fs";
import {execFileSync} from "node:child_process";
import {fileURLToPath} from "node:url";
import https from "node:https";

const [fixture, tlsPort, httpPort, personalOnlyPort] = process.argv.slice(2);
const admin = JSON.parse(readFileSync(fixture));
const keyPath = "/api/account/model-key?provider=";
async function call(method, path, token, input, status = 200, port = tlsPort) {
  const response = await fetch("https://localhost:" + port + path, {
    method, headers: {"Content-Type": "application/json", Authorization: "Bearer " + token},
    body: input === undefined ? undefined : JSON.stringify(input)
  });
  const text = await response.text();
  assert.equal(response.status, status, path + " status " + response.status);
  return {response, text, data: () => JSON.parse(text)};
}
const login = async credentials => (await call("POST", "/api/auth/token", "", credentials)).data().token;
function sql(statement) {
  return execFileSync("mysql", ["--defaults-file=" + process.env.TEST_MYSQL_DEFAULTS,
    "--socket=" + process.env.TEST_MYSQL_SOCKET, "--protocol=socket", "--batch", "--skip-column-names",
    process.env.HEALTHYKEEP_MYSQL_DATABASE], {input: statement, encoding: "utf8"}).trim();
}
const owner = await login(admin);
const credentials = {username: "byok" + randomBytes(6).toString("hex"), password: randomBytes(24).toString("hex")};
await call("POST", "/api/auth/register", "", credentials);
const account = (await call("GET", "/api/admin/accounts", owner)).data().accounts.find(row => row.username === credentials.username);
await call("POST", "/api/admin/review", owner, {id: account.id, status: "approved"});
const other = await login(credentials);
// Historical metadata may outlive the cached report text after a report is deleted.
const fixtureMember = Number(account.id);
assert.ok(Number.isSafeInteger(fixtureMember) && fixtureMember > 0);
const testHistory = Array.from({length:24}, (_,index) => `'archive-list-${index}'`);
sql("INSERT INTO analysis_history(member,fingerprint,title,provider,scope,through_day,context_day,created_at) VALUES " +
  testHistory.map(fingerprint => `(${fixtureMember},${fingerprint},${fingerprint},'GPT','metric','','',1)`).join(","));
sql("INSERT INTO summaries(member,fingerprint,summary) VALUES " +
  testHistory.slice(0,23).map(fingerprint => `(${fixtureMember},${fingerprint},'fixture')`).join(","));
const firstHistory = (await call("GET", "/api/analysis/history", other)).data();
assert.equal(firstHistory.total,23);
assert.equal(firstHistory.entries.length,20);
assert.equal(firstHistory.hasMore,true);
const restHistory = (await call("GET", "/api/analysis/history?id=" + firstHistory.entries.at(-1).id, other)).data();
assert.equal(restHistory.total,23);
assert.equal(restHistory.hasMore,false);
assert.deepEqual([...firstHistory.entries, ...restHistory.entries].map(row => row.title),
  Array.from({length:23},(_,index) => "archive-list-" + (22-index)));
const path = keyPath + "GPT";
const plain = "fixture-" + randomBytes(24).toString("hex");
let streamRound = 0, dsPass = 0, releaseFirst;
const firstOutputSeen = new Promise(resolve => { releaseFirst = resolve; });
const pdf = Buffer.alloc(8 * 1024 * 1024, 0xa5);
pdf.write("%PDF-1.7");
const png = Buffer.from("89504e470d0a1a0a", "hex");
const gptPdf = Buffer.from("%PDF-1.7\n% synthetic fixture\n%%EOF\n");
let gptDocuments = 0;
let gptDuplicateFixture = false;
let releaseDraft;
let uploadCount = 0, deleteCount = 0, pdfRounds = 0, imageRounds = 0, rejectChat = false;
const upstream = https.createServer({
  cert: readFileSync(process.env.HEALTHYKEEP_PERSONAL_CA),
  key: readFileSync(process.env.TEST_TLS_KEY)
}, async (req, res) => {
  if (req.url.startsWith("/Route")) {
    const [, route, kind] = req.url.split("/");
    const chunks = [];
    for await (const chunk of req) chunks.push(chunk);
    const input = JSON.parse(Buffer.concat(chunks));
    assert.equal(input.model, route + "-" + kind);
    assert.equal(req.headers.authorization, kind === "personal" ? "Bearer " + route + "-secret" : undefined);
    res.setHeader("Content-Type", "application/json");
    return res.end(JSON.stringify({choices:[{message:{content:JSON.stringify({day:"2025-01-01",sex:"unknown",metrics:[{name:"体重",value:"60",unit:"kg",reference:""}]})}}]}));
  }
  assert.equal(req.headers.authorization, "Bearer " + plain);
  const chunks = [];
  for await (const chunk of req) chunks.push(chunk);
  const body = Buffer.concat(chunks);
  if (req.url === "/files" && req.method === "POST") {
    const form = await new Response(body, {headers: {"Content-Type": req.headers["content-type"]}}).formData();
    assert.deepEqual([...form.keys()], ["purpose","expires_after[anchor]","expires_after[seconds]","file"]);
    assert.equal(form.get("purpose"), "rich_layout_recognition");
    assert.equal(form.get("expires_after[anchor]"), "created_at");
    assert.equal(form.get("expires_after[seconds]"), "3600");
    assert.ok(Buffer.from(await form.get("file").arrayBuffer()).equals(pdf));
    ++uploadCount;
    res.setHeader("Content-Type", "application/json");
    return res.end(JSON.stringify({id:"file-api-fixture-" + uploadCount}));
  }
  if (req.method === "DELETE") {
    assert.equal(req.url, "/files/file-api-fixture-" + uploadCount);
    ++deleteCount;
    return res.end("{}");
  }
  const input = JSON.parse(body);
  const parts = input.messages.at(-1).content;
  if (Array.isArray(parts)) {
    if (input.model === "gpt-4.1-mini") {
      if (parts[0].type === "file") {
        assert.deepEqual(parts[0], {type:"file",file:{filename:"report.pdf",file_data:"data:application/pdf;base64," + gptPdf.toString("base64")}});
      } else {
        assert.deepEqual(parts[0], {type:"image_url",image_url:{url:"data:image/png;base64," + png.toString("base64")}});
      }
      ++gptDocuments;
      res.setHeader("Content-Type", "application/json");
      if (gptDuplicateFixture === "oversize" || gptDuplicateFixture === "long") {
        const row = {name:"合成项目",value:"0.46",unit:"L/L",reference:gptDuplicateFixture === "long" ? "1".repeat(81) : "0.4~0.5",sourcePage:1};
        const metrics = Array.from({length:gptDuplicateFixture === "oversize" ? 251 : 1}, () => row);
        return res.end(JSON.stringify({choices:[{message:{content:JSON.stringify({day:"2017-02-28",sex:"unknown",metrics})}}]}));
      }
      if (gptDuplicateFixture) {
        const ref = gptDocuments % 2 ? "0.40～0.50 L/L" : "0.4 ~ 0.5 L/L";
        const metrics = [
          {name:"合成项目",value:gptDocuments % 2 ? "0.460" : "0.46",unit:"L/L",reference:ref,sourcePage:0},
          {name:"合成项目",value:"0.46",unit:"L/L",reference:"0.4~0.5 L/L",sourcePage:0},
          {name:"合成项目",value:"0.46",unit:"L/L",reference:"0.4 至 0.5 L/L",sourcePage:2},
          {name:"合成项目",value:"0.46",unit:"L/L",reference:"0.4~0.6 L/L",sourcePage:3},
          {name:"合成项目",value:"0.47",unit:"L/L",reference:ref,sourcePage:4}
        ];
        return res.end(JSON.stringify({choices:[{message:{content:JSON.stringify({day:"2017-02-28",sex:"unknown",metrics})}}]}));
      }
      return res.end(JSON.stringify({choices:[{message:{content:JSON.stringify({day:"",sex:"unknown",metrics:[{name:"体重",value:"60",unit:"kg",reference:""}]})}}]}));
    }
    assert.equal(input.model, "deepseek-flash");
    assert.deepEqual(input.thinking, {type:"disabled"});
    const file = parts.find(p => p.type === "file");
    let value = "5.15";
    if (file) {
      assert.deepEqual(file, {type:"file",file_id:"file-api-fixture-" + uploadCount});
      if (rejectChat) { res.writeHead(429); return res.end("fixture"); }
      ++pdfRounds;
      if (pdfRounds === 2) value = "5.16";
      if (pdfRounds === 3) assert.deepEqual(JSON.parse(parts.find(p => p.type === "text").text).conflictFields, ["空腹血葡萄糖"]);
    } else {
      assert.equal(parts[0].image_url.url, "data:image/png;base64," + png.toString("base64"));
      ++imageRounds;
    }
    const content = JSON.stringify({day:"",sex:"unknown",metrics:[{name:"空腹血葡萄糖",value,unit:"mmol/L",reference:"3.9—6.1",sourcePage:file ? 2 : 0}]});
    if (input.stream) {
      res.writeHead(200, {"Content-Type":"text/event-stream"});
      res.write('data: {"choices":[{"delta":{"reasoning_content":"working"}}]}\n\n');
      if (!releaseDraft) await new Promise(resolve => {releaseDraft = resolve;});
      res.end("data: " + JSON.stringify({choices:[{delta:{content}}]}) + "\n\ndata: [DONE]\n\n");
      return;
    }
    res.setHeader("Content-Type", "application/json");
    return res.end(JSON.stringify({choices:[{message:{content}}]}));
  }
  if (input.model === "deepseek-flash") {
    assert.deepEqual(input.thinking, {type:"disabled"});
    ++dsPass;
    if (dsPass === 3) {
      const review = JSON.parse(input.messages.at(-1).content);
      assert.deepEqual(review.conflictFields, ["体检人性别"]);
    }
  } else {
    assert.equal(input.model, "gpt-4.1-mini");
    assert.equal(input.thinking, undefined);
  }
  const text = input.messages.at(-1).content;
  if (input.stream && text === "idle-fixture") return;
  if (input.stream && !text.startsWith("error")) {
    ++streamRound;
    res.writeHead(200, {"Content-Type": "text/event-stream"});
    res.write('data: {"choices":[{"delta":{"reasoning_content":"private scratch"}}]}\r\n\r\n');
    if (streamRound === 1) {
      await firstOutputSeen;
      // Cross the old 75-second deadline while the model is producing deltas.
      for (let tick = 0; tick < 4; ++tick) {
        await new Promise(resolve => setTimeout(resolve, 19500));
        res.write('data: {"choices":[{"delta":{"reasoning_content":"private scratch"}}]}\n\n');
      }
    }
    const answer = JSON.stringify({day:"2025-01-01",sex:"unknown",
      metrics:[{name:"体重",value:streamRound === 2 ? "61" : "60",unit:"kg",reference:""}]});
    const event = JSON.stringify({choices:[{delta:{content:answer}}]});
    res.write("da");
    res.end("ta: " + event + "\n\ndata: [DONE]\n\n");
    return;
  }
  if (text === "timeout") return;
  if (/^error/.test(text)) {
    res.writeHead(Number(text.slice(5)), {"Content-Type": "application/problem+json"});
    return res.end(JSON.stringify({message: "test", authorization: "Bearer " + plain}));
  }
  res.setHeader("Content-Type", "application/json");
  res.end(JSON.stringify({choices: [{message: {content: JSON.stringify({
    day: "2025-01-01", sex: input.model === "deepseek-flash" && dsPass === 2 ? "male" : "unknown",
    metrics: input.model === "deepseek-flash" && dsPass === 3 ? [] : [{name: "体重", value: "60", unit: "kg", reference: ""}]
  })}}]}));
});
await new Promise(resolve => upstream.listen(Number(process.env.TEST_PERSONAL_PORT), "127.0.0.1", resolve));
try {
  const routeDraft = (provider, token, status = 200) => call("POST", "/api/import/draft", token, {provider, consent:true, text:"route fixture"}, status);
  const routes = (await call("GET", "/api/archive", other)).data();
  assert.ok(routes.providers.includes("RouteA") && routes.providers.includes("RouteB"));
  assert.ok(routes.documentProviders.includes("RouteA") && routes.documentProviders.includes("RouteB"));
  await routeDraft("RouteA", other);
  await routeDraft("RouteB", other);
  const memberId = sql("SELECT member_id FROM accounts WHERE member_id=" + Number(account.id));
  assert.ok(memberId);
  sql("UPDATE model_route_usage SET count=12 WHERE member=" + memberId + " AND provider='RouteA' AND importing=1");
  await routeDraft("RouteA", other, 429);
  await routeDraft("RouteB", other);
  for (const route of ["RouteA", "RouteB"]) {
    const upload = (await call("POST", keyPath + route, other)).data();
    const routeIv = randomBytes(12);
    const routeCipher = createCipheriv("aes-256-gcm", Buffer.from(upload.uploadKey, "hex"), routeIv);
    routeCipher.setAAD(Buffer.from(route));
    const encrypted = Buffer.concat([routeCipher.update(route + "-secret"), routeCipher.final()]);
    await call("PUT", keyPath + route, other, {version:upload.version,envelope:Buffer.concat([routeIv,routeCipher.getAuthTag(),encrypted]).toString("hex")});
    await routeDraft(route, other);
  }
  await call("DELETE", keyPath + "RouteA", other);
  await routeDraft("RouteA", other, 429);
  await routeDraft("RouteB", other);
  await call("DELETE", keyPath + "RouteB", other);
  const http = await fetch("http://127.0.0.1:" + httpPort + path, {
    headers: {Authorization: "Bearer " + owner, "X-HealthyKeep-Tls": process.env.HEALTHYKEEP_TLS_PROXY_TOKEN}
  });
  assert.equal(http.status, 403);
  await call("GET", path, "", undefined, 401);
  async function checkPersonalGpt(token, enabled) {
    const routes = (await call("GET", "/api/archive", token, undefined, 200, personalOnlyPort)).data();
    assert.equal(routes.providers.includes("GPT"), enabled);
    assert.equal(routes.documentProviders.includes("GPT"), enabled);
  }
  await checkPersonalGpt(owner, false);
  await call("POST", "/api/import/draft", owner, {provider:"GPT",consent:true,text:"synthetic"}, 400, personalOnlyPort);
  const init = (await call("POST", path, owner, undefined, 200, personalOnlyPort)).data();
  const iv = randomBytes(12);
  const cipher = createCipheriv("aes-256-gcm", Buffer.from(init.uploadKey, "hex"), iv);
  cipher.setAAD(Buffer.from("GPT"));
  const ciphertext = Buffer.concat([cipher.update(plain, "utf8"), cipher.final()]);
  const input = {version: init.version, envelope: Buffer.concat([iv, cipher.getAuthTag(), ciphertext]).toString("hex")};
  await call("PUT", path, owner, {apiKey: plain}, 400);
  await call("PUT", path, other, input, 400);
  await call("PUT", keyPath + "DeepSeek", owner, input, 400);
  await call("PUT", path, owner, {...input, envelope: input.envelope.slice(0,-2) + (input.envelope.endsWith("00") ? "01" : "00")}, 400);
  assert.equal((await call("PUT", path, owner, input, 200, personalOnlyPort)).data().configured, true);
  await checkPersonalGpt(owner, true);
  await checkPersonalGpt(other, false);
  assert.equal((await call("GET", path, other)).data().configured, false);
  const state = (await call("GET", path, owner)).data();
  assert.equal(state.configured, true);
  assert.ok(!state.uploadKey && !JSON.stringify(state).includes(plain));
  const gptImage = await fetch("https://localhost:" + tlsPort + "/api/import/draft?provider=GPT&consent=true", {
    method:"POST", headers:{Authorization:"Bearer " + owner, "Content-Type":"image/png"}, body:png
  });
  assert.equal(gptImage.status, 200);
  assert.equal((await gptImage.json()).attempts, 2);
  const gptDocument = await fetch("https://localhost:" + personalOnlyPort + "/api/import/draft?provider=GPT&consent=true", {
    method:"POST", headers:{Authorization:"Bearer " + owner, "Content-Type":"application/pdf"}, body:gptPdf
  });
  assert.equal(gptDocument.status, 200);
  assert.equal((await gptDocument.json()).attempts, 2);
  assert.equal(gptDocuments, 4);
  const stagedGpt = await fetch("https://localhost:" + tlsPort + "/api/report/source?name=duplicates.pdf", {
    method:"POST", headers:{Authorization:"Bearer " + owner, "Content-Type":"application/pdf"}, body:gptPdf
  });
  assert.equal(stagedGpt.status, 200);
  const gptSourceId = (await stagedGpt.json()).sourceId;
  gptDuplicateFixture = true;
  const duplicates = await fetch("https://localhost:" + tlsPort + "/api/import/draft?provider=GPT&consent=true&id=" + gptSourceId, {
    method:"POST", headers:{Authorization:"Bearer " + owner, "Content-Type":"application/pdf"}
  });
  assert.equal(duplicates.status, 200);
  const recognizedDuplicates = await duplicates.json();
  assert.equal(recognizedDuplicates.attempts, 2);
  assert.deepEqual(recognizedDuplicates.metrics.map(m => [m.value,m.reference,m.sourcePage]), [
    ["0.460","0.40～0.50 L/L",2], ["0.46","0.4~0.6 L/L",3], ["0.47","0.40～0.50 L/L",4]
  ]);
  gptDuplicateFixture = false;
  const legacy = {day:"2017-02-28",sex:"unknown",attempts:2,metrics:[
    {name:"合成项目",value:"0.460",unit:"L/L",reference:"0.40～0.50 L/L",sourcePage:0},
    {name:"合成项目",value:"0.46",unit:"L/L",reference:"0.4~0.5 L/L",sourcePage:0},
    {name:"合成项目",value:"0.46",unit:"L/L",reference:"0.4 至 0.5 L/L",sourcePage:2},
    {name:"合成项目",value:"0.46",unit:"L/L",reference:"0.4~0.6 L/L",sourcePage:3},
    {name:"合成项目",value:"0.47",unit:"L/L",reference:"0.40～0.50 L/L",sourcePage:4}
  ]};
  const emptyLegacy = {...legacy,metrics:[]};
  sql("UPDATE pending_imports SET draft=CONVERT(X'" + Buffer.from(JSON.stringify(emptyLegacy)).toString("hex") + "' USING utf8mb4) WHERE source_id=" + Number(gptSourceId));
  assert.deepEqual((await call("GET", "/api/import/pending?id=" + gptSourceId, owner)).data().metrics, []);
  sql("UPDATE pending_imports SET draft=CONVERT(X'" + Buffer.from(JSON.stringify(legacy)).toString("hex") + "' USING utf8mb4) WHERE source_id=" + Number(gptSourceId));
  const legacyRead = (await call("GET", "/api/import/pending?id=" + gptSourceId, owner)).data();
  assert.deepEqual(legacyRead.metrics, recognizedDuplicates.metrics);
  const writeMetric = m => ({...m,sourceId:gptSourceId});
  const duplicateConfirmation = {day:"2017-02-28",sex:"unknown",confirmDraftIds:[gptSourceId]};
  await call("POST", "/api/reports", owner, {...duplicateConfirmation,metrics:legacyRead.metrics.map(writeMetric)}, 409);
  await call("GET", "/api/import/pending?id=" + gptSourceId, owner);
  const first = legacyRead.metrics[0];
  for (const reference of ["<0.4~0.5 L/L", "0.4~0.5 g/L", "0.4~0.6 L/L"]) {
    await call("POST", "/api/reports", owner, {...duplicateConfirmation,metrics:[writeMetric(first),writeMetric({...first,reference})]}, 409);
  }
  const equivalent = {...first,value:"0.46",reference:"0.4 - 0.5 L/L",sourcePage:3};
  await call("POST", "/api/reports", owner, {...duplicateConfirmation,metrics:[writeMetric(first),writeMetric(equivalent)]});
  const storedReport = (await call("GET", "/api/archive", owner)).data().reports.find(row => row.day === duplicateConfirmation.day);
  assert.equal(storedReport.metrics.length, 1);
  assert.equal(storedReport.metrics[0].reference, "0.40～0.50 L/L");
  assert.equal(storedReport.metrics[0].sourcePage, 2);
  await call("GET", "/api/import/pending?id=" + gptSourceId, owner, undefined, 404);
  for (const mode of ["oversize", "long"]) {
    gptDuplicateFixture = mode;
    const invalid = await fetch("https://localhost:" + tlsPort + "/api/import/draft?provider=GPT&consent=true", {
      method:"POST", headers:{Authorization:"Bearer " + owner, "Content-Type":"application/pdf"}, body:gptPdf
    });
    assert.equal(invalid.status, 422, mode + " must be rejected before duplicate matching");
  }
  gptDuplicateFixture = false;
  const otherPdf = Buffer.from("%PDF-1.7\n% another synthetic fixture\n%%EOF\n");
  const secondSource = await fetch("https://localhost:" + tlsPort + "/api/report/source?name=other.pdf", {
    method:"POST", headers:{Authorization:"Bearer " + owner, "Content-Type":"application/pdf"}, body:otherPdf
  });
  assert.equal(secondSource.status, 200);
  const secondSourceId = (await secondSource.json()).sourceId;
  await call("POST", "/api/reports", owner, {day:"2016-02-28",sex:"unknown",metrics:[
    writeMetric(first), {...equivalent,sourceId:secondSourceId}
  ]}, 409);
  await call("POST", "/api/reports", owner, {day:"2016-02-28",sex:"unknown",metrics:[
    writeMetric(first), {...first,sourceId:secondSourceId}
  ]});
  const crossSourceReport = (await call("GET", "/api/archive", owner)).data().reports.find(row => row.day === "2016-02-28");
  assert.equal(crossSourceReport.metrics.length, 1);
  assert.equal(crossSourceReport.metrics[0].sourceId, gptSourceId);
  const readStored = () => sql("SELECT HEX(sealed) FROM provider_keys");
  const stored = readStored();
  assert.ok(stored && stored.toLowerCase() !== input.envelope && !Buffer.from(stored, "hex").includes(plain));
  await call("PUT", path, owner, input);
  assert.notEqual(readStored(), stored, "a second save needs a fresh storage IV");
  if (process.env.HK_TEST_ROTATE === "1") {
    const tool = fileURLToPath(new URL("../tools/rotate-provider-keys.py", import.meta.url));
    execFileSync("python3", [tool], {env: {...process.env, HEALTHYKEEP_KEY_VERSION: "2"}});
    assert.equal(sql("SELECT key_version FROM provider_keys"), "2");
    console.log("PASS: stored fixture rotated to version 2; personal calls below use the new ciphertext");
  }
  const draft = (text, code, token = owner) => call("POST", "/api/import/draft", token, {provider: "GPT", consent: true, text}, code);
  const ok = await draft("fixture", 200);
  assert.equal(ok.data().attempts, 2);
  for (const code of [401,429,503]) {
    const err = await draft("error" + code, code);
    assert.equal(err.response.headers.get("content-type"), "application/problem+json");
    assert.equal(err.response.headers.get("X-HealthyKeep-Model-Error"), "1");
    assert.deepEqual(err.data(), {message: "test", authorization: "[redacted]"});
  }
  const stream = await fetch("https://localhost:" + tlsPort + "/api/import/draft", {method:"POST",
    headers:{Accept:"text/event-stream",Authorization:"Bearer " + owner,"Content-Type":"application/json"},
    body:JSON.stringify({provider:"GPT",consent:true,text:"stream-fixture"}), signal:AbortSignal.timeout(120000)});
  assert.match(stream.headers.get("content-type"), /text\/event-stream/);
  let wire = "";
  const decoder = new TextDecoder();
  for await (const chunk of stream.body) {
    wire += decoder.decode(chunk,{stream:true});
    if (wire.includes('"phase":"output"')) releaseFirst();
  }
  assert.equal(streamRound, 3);
  assert.ok(!wire.includes("private scratch"));
  assert.match(wire, /event: result/);
  assert.match(wire, /"attempts":3/);
  assert.match(wire, /"phase":"waiting","round":3/);
  const refreshed = await login(admin);
  const dsPath = keyPath + "DeepSeek";
  async function installDeepSeek(token) {
    const dsUpload = (await call("POST", dsPath, token)).data();
    const dsIv = randomBytes(12);
    const dsCipher = createCipheriv("aes-256-gcm", Buffer.from(dsUpload.uploadKey, "hex"), dsIv);
    dsCipher.setAAD(Buffer.from("DeepSeek"));
    const dsSealed = Buffer.concat([dsCipher.update(plain),dsCipher.final()]);
    await call("PUT", dsPath, token, {version:dsUpload.version,envelope:Buffer.concat([dsIv,dsCipher.getAuthTag(),dsSealed]).toString("hex")});
  }
  await installDeepSeek(refreshed);
  const dsDraft = await call("POST", "/api/import/draft", refreshed, {provider:"DeepSeek",consent:true,text:"合成转录"});
  assert.equal(dsDraft.data().attempts,3);
  assert.equal(dsDraft.data().metrics[0].value,"60");
  const document = (type, file, token) => fetch("https://localhost:" + tlsPort + "/api/import/draft?provider=DeepSeek&consent=true", {
    method:"POST", headers:{Authorization:"Bearer " + token, "Content-Type":type}, body:file
  });
  assert.ok((await call("GET","/api/archive",refreshed)).data().documentProviders.includes("DeepSeek"));
  const parsed = await document("application/pdf", pdf, refreshed);
  assert.equal(parsed.status, 200);
  const parsedDraft = await parsed.json();
  assert.equal(parsedDraft.attempts, 3);
  assert.equal(parsedDraft.metrics[0].sourcePage,2);
  assert.equal(parsedDraft.metrics[0].value, "5.15");
  assert.deepEqual([uploadCount,pdfRounds,deleteCount], [1,3,1]);
  assert.equal((await document("image/png",png,refreshed)).status, 200);
  assert.equal(imageRounds, 2);
  rejectChat = true;
  assert.equal((await document("application/pdf",pdf,refreshed)).status, 429);
  assert.deepEqual([uploadCount,deleteCount], [2,2]);
  rejectChat = false;
  const draftOwner = await login(credentials);
  await installDeepSeek(draftOwner);
  const staged = await fetch("https://localhost:" + tlsPort + "/api/report/source?name=fixture.pdf",{
    method:"POST",headers:{Authorization:"Bearer " + draftOwner,"Content-Type":"application/pdf"},body:pdf
  });
  assert.equal(staged.status,200);
  const {sourceId} = await staged.json();
  const detached = new AbortController();
  const started = await fetch("https://localhost:" + tlsPort + "/api/import/draft?provider=DeepSeek&consent=true&id=" + sourceId,{
    method:"POST",headers:{Authorization:"Bearer " + draftOwner,"Content-Type":"application/pdf",Accept:"text/event-stream"},signal:detached.signal
  });
  const pendingReader = started.body.getReader();
  let updates = "";
  while (!updates.includes('"phase":"output"')) {
    const next = await pendingReader.read();
    assert.equal(next.done,false);
    updates += new TextDecoder().decode(next.value);
  }
  detached.abort();
  await pendingReader.cancel().catch(() => {});
  await new Promise(resolve => setTimeout(resolve,1500));
  releaseDraft();
  const returned = await login(credentials);
  let sources = [];
  for(let i=0;i<50 && !sources.length;i++) {
    sources = (await call("GET","/api/import/pending",returned)).data().sources;
    if (!sources.length) await new Promise(resolve => setTimeout(resolve,100));
  }
  assert.ok(sources.some(source => source.id === sourceId && source.name === "fixture.pdf"));
  const pendingPath = "/api/import/pending?id=" + sourceId;
  const otherSession = await login(admin);
  await call("GET",pendingPath,otherSession,undefined,404);
  assert.deepEqual((await call("GET","/api/import/pending",otherSession)).data().sources,[]);
  await call("GET","/api/report/source?id=" + sourceId,otherSession,undefined,404);
  await call("GET",pendingPath,"invalid-session",undefined,401);
  const pending = (await call("GET",pendingPath,returned)).data();
  assert.equal(pending.metrics[0].value,"5.15");
  assert.equal(pending.metrics[0].sourcePage,2);
  const confirmation = {day:"2018-02-28",sex:"unknown",confirmDraftIds:[sourceId],metrics:pending.metrics.map(m => ({...m,sourceId}))};
  await call("POST","/api/reports",returned,{...confirmation,day:"invalid"},400);
  await call("GET",pendingPath,returned);
  assert.ok(!(await call("GET","/api/archive",returned)).data().reports.some(r => r.day === confirmation.day));
  await call("POST","/api/reports",returned,confirmation);
  await call("GET",pendingPath,returned,undefined,404);
  assert.ok((await call("GET","/api/archive",returned)).data().reports.find(r => r.day === confirmation.day).sources.some(s => s.id === sourceId));
  // The next draft links the very same PDF bytes as the saved report.
  const originalBase = "https://localhost:" + tlsPort;
  const stageAgain = await fetch(originalBase + "/api/report/source?name=second-copy.pdf", {
    method:"POST", headers:{Authorization:"Bearer " + returned,"Content-Type":"application/pdf"}, body:pdf
  });
  assert.equal(stageAgain.status,200);
  const discardId = (await stageAgain.json()).sourceId;
  assert.notEqual(discardId,sourceId);
  const parsedAgain = await fetch(originalBase + "/api/import/draft?provider=DeepSeek&consent=true&id=" + discardId, {
    method:"POST",headers:{Authorization:"Bearer " + returned,"Content-Type":"application/pdf"}
  });
  assert.equal(parsedAgain.status,200);
  await parsedAgain.json();
  const discard = (session,ids,status) => call("DELETE","/api/import/pending",session,{sourceIds:ids},status);
  await discard("invalid-session",[discardId],401);
  await discard(otherSession,[discardId],404);
  await discard(returned,[],400);
  await discard(returned,[discardId,sourceId],404);
  await call("GET","/api/import/pending?id=" + discardId,returned);
  assert.deepEqual((await discard(returned,[discardId],200)).data(),{deleted:true});
  const signedInAgain = await login(credentials);
  assert.deepEqual((await call("GET","/api/import/pending",signedInAgain)).data().sources,[]);
  await call("GET","/api/report/source?id=" + discardId,signedInAgain,undefined,404);
  const savedOriginal = await fetch(originalBase + "/api/report/source?id=" + sourceId, {headers:{Authorization:"Bearer " + signedInAgain}});
  assert.equal(savedOriginal.status,200);
  assert.deepEqual(Buffer.from(await savedOriginal.arrayBuffer()),pdf);
  await call("POST","/api/reports",signedInAgain,{...confirmation,confirmDraftIds:[discardId]},409);
  await call("DELETE", dsPath, refreshed);
  assert.ok((await call("GET","/api/archive",refreshed)).data().documentProviders.includes("DeepSeek"));
  assert.equal((await document("image/png",png,refreshed)).status,429);
  const failed = await fetch("https://localhost:" + tlsPort + "/api/import/draft", {method:"POST",
    headers:{Accept:"text/event-stream",Authorization:"Bearer " + refreshed,"Content-Type":"application/json"},
    body:JSON.stringify({provider:"GPT",consent:true,text:"error429"})});
  const failure = await failed.text();
  assert.match(failure, /event: error/);
  assert.match(failure, /"status":429/);
  assert.ok(!failure.includes(plain));
  const idle = await fetch("https://localhost:" + tlsPort + "/api/import/draft", {method:"POST",
    headers:{Accept:"text/event-stream",Authorization:"Bearer " + refreshed,"Content-Type":"application/json"},
    body:JSON.stringify({provider:"GPT",consent:true,text:"idle-fixture"}), signal:AbortSignal.timeout(125000)});
  const idleEvents = await idle.text();
  assert.match(idleEvents, /"status":504/);
  assert.match(idleEvents, /连续 100 秒/);
  await draft("timeout", 504, await login(admin));
  upstream.closeAllConnections();
  await new Promise(resolve => upstream.close(resolve));
  const fresh = await login(admin);
  await draft("offline", 502, fresh);
  assert.equal((await call("DELETE", path, fresh)).data().configured, false);
  await checkPersonalGpt(fresh, false);
  await draft("platform limit", 429, fresh);
  console.log("PASS: TLS, account-bound AES, isolated routes, personal calls past platform quota, upstream errors and revocation");
} finally {
  upstream.closeAllConnections();
  upstream.close();
}
