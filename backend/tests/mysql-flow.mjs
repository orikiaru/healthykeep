// Use two disposable members in an isolated test database.
import assert from 'node:assert/strict';
import http from 'node:http';
import {readFileSync} from 'node:fs';

const {alice, bob} = JSON.parse(readFileSync(process.argv[2], 'utf8').replace(/^\uFEFF/, ''));
const base = 'http://127.0.0.1:' + (process.env.TEST_HTTP_PORT || '18766');
async function api(token, method, path, body, status=200) {
  const response = await fetch(base + '/api/' + path, {
    method, headers: {Authorization:'Bearer ' + token, 'Content-Type':'application/json'},
    body: body === undefined ? undefined : JSON.stringify(body)
  });
  const text = await response.text();
  assert.equal(response.status, status, method + ' ' + path + ' ' + text);
  const contentType = response.headers.get('content-type') || '';
  if (!response.ok) {
    assert.match(contentType, /^text\/plain\s*;\s*charset=utf-8$/i);
    assert.ok(text.trim());
    return text;
  }
  assert.match(contentType, /^application\/json\b/i);
  const result = JSON.parse(text);
  assert.ok(result !== null && typeof result === 'object' && !Array.isArray(result));
  return result;
}
const metric = value => ({name:'体重',value,unit:'kg',reference:'50~70'});
const report = (day,value) => ({day,metrics:[metric(value)]});
const get = token => api(token,'GET','archive');
assert.equal((await get(alice)).reports.length,0,'use an empty test archive');
assert.match(await api('invalid','GET','archive',undefined,401), /访问码/);
assert.match(await api(alice,'GET','report?id=2x',undefined,400), /报告编号/);
assert.match(await api(alice,'POST','reports',{day:'2024-01-01',metrics:'wrong type'},400), /格式/);
assert.match(await api(alice,'POST','summary',{provider:'DeepSeek',consent:1},400), /格式/);
assert.deepEqual(await api(alice,'POST','reports',report('2024-01-01','60')), {saved:true});
await api(alice,'POST','reports',report('2025-01-01','62'));
await api(alice,'POST','reports',report('2025-01-01','99'),409);
const archive = await get(alice);
assert.equal(archive.comparison[0].delta,'+2');
assert.equal((await get(bob)).reports.length,0);
const current=archive.reports[0];
const detail=await api(alice,'GET','report?id='+current.id);
assert.equal(detail.previousDay,'2024-01-01');
assert.equal(detail.rows[0].current.value,'62');
const first=await api(alice,'GET','report?id='+archive.reports[1].id);
assert.equal(first.previousDay,null);
assert.equal(first.rows[0].previous,null);
assert.equal(first.rows[0].delta,null);
assert.match(await api(bob,'GET','report?id='+current.id,undefined,404), /报告/);
const path='reports?id='+current.id;
const update={...report(current.day,'61'),revision:current.revision};
await api(bob,'PUT',path,update,409);
await api(bob,'DELETE',path,{revision:current.revision},409);
await api(alice,'PUT',path,{...update,day:'2024-01-01'},409);
assert.equal((await get(alice)).reports[0].metrics[0].value,'62');
await api(alice,'PUT',path,update);
await api(alice,'PUT',path,update,409);
assert.equal((await get(alice)).comparison[0].delta,'+1');

let calls=0;
let allDisagree=false;
const relay=http.createServer(async(req,res)=>{
  const chunks=[];
  for await (const chunk of req) chunks.push(chunk);
  const request=JSON.parse(Buffer.concat(chunks));
  assert.equal(req.url,'/v1/chat/completions');
  assert.equal(req.headers.authorization,undefined);
  const importing=request.messages[0].content.includes('转录协议');
  if(importing) calls++;
  const weight=allDisagree?String(60+calls):calls===2?'63':'62';
  const content=importing?JSON.stringify(report('2025-01-01',weight)):'合成摘要';
  res.setHeader('Content-Type','application/json');
  res.end(JSON.stringify({choices:[{message:{content}}]}));
});
await new Promise(resolve=>relay.listen(Number(process.env.TEST_RELAY_PORT||18400),'127.0.0.1',resolve));
try {
  const selector={provider:'DeepSeek',consent:true};
  const draft=await api(alice,'POST','import/draft',{...selector,text:'合成报告'});
  assert.equal(draft.attempts,3);
  assert.equal(draft.metrics[0].value,'62');
  assert.equal((await api(alice,'POST','summary',selector)).cached,false);
  assert.equal((await api(alice,'POST','summary',selector)).cached,true);
  allDisagree=true;
  for(let i=0;i<3;i++){
    await api(alice,'POST','import/draft',{...selector,text:'模拟三次分歧'},422);
  }
  await api(alice,'POST','import/draft',{...selector,text:'超出每日预算'},429);
  assert.equal(calls,12);
} finally { relay.close(); relay.closeAllConnections(); }
for(const row of (await get(alice)).reports) {
  assert.deepEqual(await api(alice,'DELETE','reports?id='+row.id,{revision:row.revision}), {deleted:true});
}
assert.equal((await get(alice)).reports.length,0);
console.log('MySQL archive, rollback, isolation, model quota, retry and cache paths passed');
