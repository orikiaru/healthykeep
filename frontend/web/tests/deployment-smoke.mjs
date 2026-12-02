import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";

// Pass the deployed Web root and run against the dist from that release.
if (!process.argv[2]) throw Error("用法：node frontend/web/tests/deployment-smoke.mjs <Web 根地址>");
const root = new URL(process.argv[2].replace(/\/?$/, "/"));
const dist = new URL("../dist/", import.meta.url);
async function verifyAsset(path, remotePath = path) {
  const expected = await readFile(new URL(path, dist));
  const response = await fetch(new URL(remotePath, root), { cache: "no-store", signal: AbortSignal.timeout(10000) });
  assert.equal(response.status, 200, path);
  const actual = Buffer.from(await response.arrayBuffer());
  assert.ok(actual.equals(expected), path + " 与本地本次构建的文件不同");
  return expected;
}
const html = (await verifyAsset("index.html", "./")).toString("utf8");
assert.equal((await verifyAsset("mobile/index.html", "mobile/")).toString("utf8"), html, "根入口应加载同一共享客户端");
const desktop = (await verifyAsset("desktop.html")).toString("utf8");
for (const [entry, prefix] of [[html, "/mobile/assets/"], [desktop, "./assets/"]]) {
  const assets = Array.from(entry.matchAll(/(?:src|href)="([^"]+)"/g), match => match[1]).filter(path => path.startsWith(prefix));
  assert.ok(assets.some(path => path.endsWith(".js")) && assets.some(path => path.endsWith(".css")), "缺少入口资源");
  await Promise.all(assets.map(path => verifyAsset(path.replace(/^\//, ""))));
}
const archive = await fetch(new URL("api/archive", root), { signal: AbortSignal.timeout(10000) });
assert.equal(archive.status, 401, "匿名读取档案");
assert.match(archive.headers.get("content-type") || "", /^text\/plain\s*;\s*charset=utf-8$/i);
assert.ok((await archive.text()).trim(), "应返回未登录说明");
console.log("PASS: 线上入口与本次构建一致，匿名档案请求返回 401。");
