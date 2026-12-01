import assert from "node:assert/strict";
import {createCipheriv, randomBytes} from "node:crypto";
import {readFileSync} from "node:fs";
import {execFileSync} from "node:child_process";
import {fileURLToPath} from "node:url";
import https from "node:https";

const [fixture, tlsPort, httpPort] = process.argv.slice(2);
const admin = JSON.parse(readFileSync(fixture));
const keyPath = "/api/account/model-key?provider=";
async function call(method, path, token, input, status = 200) {
  const response = await fetch("https://localhost:" + tlsPort + path, {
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
const path = keyPath + "GPT";
const plain = "fixture-" + randomBytes(24).toString("hex");
let streamRound = 0, dsPass = 0, releaseFirst;
const firstOutputSeen = new Promise(resolve => { releaseFirst = resolve; });
const upstream = https.createServer({
  cert: readFileSync(process.env.HEALTHYKEEP_PERSONAL_CA),
  key: readFileSync(process.env.TEST_TLS_KEY)
}, async (req, res) => {
  assert.equal(req.headers.authorization, "Bearer " + plain);
  let body = "";
  for await (const chunk of req) body += chunk;
  const input = JSON.parse(body);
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
  const http = await fetch("http://127.0.0.1:" + httpPort + path, {
    headers: {Authorization: "Bearer " + owner, "X-HealthyKeep-Tls": process.env.HEALTHYKEEP_TLS_PROXY_TOKEN}
  });
  assert.equal(http.status, 403);
  await call("GET", path, "", undefined, 401);
  const init = (await call("POST", path, owner)).data();
  const iv = randomBytes(12);
  const cipher = createCipheriv("aes-256-gcm", Buffer.from(init.uploadKey, "hex"), iv);
  cipher.setAAD(Buffer.from("GPT"));
  const ciphertext = Buffer.concat([cipher.update(plain, "utf8"), cipher.final()]);
  const input = {version: init.version, envelope: Buffer.concat([iv, cipher.getAuthTag(), ciphertext]).toString("hex")};
  await call("PUT", path, owner, {apiKey: plain}, 400);
  await call("PUT", path, other, input, 400);
  await call("PUT", keyPath + "DeepSeek", owner, input, 400);
  await call("PUT", path, owner, {...input, envelope: input.envelope.slice(0,-2) + (input.envelope.endsWith("00") ? "01" : "00")}, 400);
  assert.equal((await call("PUT", path, owner, input)).data().configured, true);
  assert.equal((await call("GET", path, other)).data().configured, false);
  const state = (await call("GET", path, owner)).data();
  assert.equal(state.configured, true);
  assert.ok(!state.uploadKey && !JSON.stringify(state).includes(plain));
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
  const dsUpload = (await call("POST", dsPath, refreshed)).data();
  const dsIv = randomBytes(12);
  const dsCipher = createCipheriv("aes-256-gcm", Buffer.from(dsUpload.uploadKey, "hex"), dsIv);
  dsCipher.setAAD(Buffer.from("DeepSeek"));
  const dsSealed = Buffer.concat([dsCipher.update(plain),dsCipher.final()]);
  await call("PUT", dsPath, refreshed, {version:dsUpload.version,envelope:Buffer.concat([dsIv,dsCipher.getAuthTag(),dsSealed]).toString("hex")});
  const dsDraft = await call("POST", "/api/import/draft", refreshed, {provider:"DeepSeek",consent:true,text:"合成转录"});
  assert.equal(dsDraft.data().attempts,3);
  assert.equal(dsDraft.data().metrics[0].value,"60");
  await call("DELETE", dsPath, refreshed);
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
  await draft("platform limit", 429, fresh);
  console.log("PASS: TLS, account-bound AES, isolated routes, personal calls past platform quota, upstream errors and revocation");
} finally {
  upstream.closeAllConnections();
  upstream.close();
}
