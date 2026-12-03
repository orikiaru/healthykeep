// Run against an isolated service. The private fixture names an approved test administrator.
import assert from 'node:assert/strict';
import http from 'node:http';
import https from 'node:https';
import {readFileSync} from 'node:fs';
import {execFileSync} from 'node:child_process';
import {createHash, randomBytes} from 'node:crypto';
import {setTimeout as delay} from 'node:timers/promises';

const gatewayKey = readFileSync(0, 'utf8');
assert.ok(gatewayKey.length >= 32, 'synthetic gateway key is required');
const adminCredentials = JSON.parse(readFileSync(process.argv[2], 'utf8').replace(/^\uFEFF/, ''));
const base = 'http://127.0.0.1:' + (process.env.TEST_HTTP_PORT || '18766');
const promptConfig = JSON.parse(readFileSync(process.env.HEALTHYKEEP_PROMPTS || new URL('../deploy/config/model-prompts.json', import.meta.url), 'utf8'));
const prompts = Object.fromEntries(Object.entries(promptConfig).filter(([, lines]) => Array.isArray(lines)).map(([key, lines]) => [key, lines.join('\n')]));
async function api(token, method, path, body, status=200) {
  const response = await fetch(base + '/api/' + path, {
    method, headers: {...(token && {Authorization:'Bearer ' + token}), 'Content-Type':'application/json'},
    body: body === undefined ? undefined : JSON.stringify(body)
  });
  const text = await response.text();
  assert.equal(response.status, status, method + ' ' + path + ' returned ' + response.status);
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
const signIn = (credentials, expected = 200) => api('', 'POST', 'auth/token', credentials, expected);
const password = () => randomBytes(24).toString('base64url');
const testId = randomBytes(6).toString('hex');
const admin = await signIn(adminCredentials);
assert.deepEqual(Object.keys(admin).sort(), ['admin', 'token']);
assert.equal(admin.admin, true);
assert.equal((await api(admin.token, 'GET', 'archive')).admin, true);
const newMember = async name => {
  const credentials = {username: name + testId, password: password()};
  const registered = await api('', 'POST', 'auth/register', credentials);
  assert.equal(registered.status, 'pending');
  assert.equal(registered.token, undefined);
  await signIn(credentials, 403);
  await signIn({...credentials, password: password()}, 401);
  await api('', 'POST', 'auth/register', credentials, 409);
  const {accounts} = await api(admin.token, 'GET', 'admin/accounts');
  const account = accounts.find(row => row.username === credentials.username);
  assert.deepEqual(Object.keys(account).sort(), ['admin', 'id', 'status', 'username']);
  assert.equal(account.admin, false);
  assert.equal(account.status, 'pending');
  const review = status => api(admin.token, 'POST', 'admin/review', {id: account.id, status});
  assert.deepEqual(await review('rejected'), {status:'rejected'});
  await signIn(credentials, 403);
  assert.deepEqual(await review('approved'), {status:'approved'});
  const session = await signIn(credentials);
  assert.equal(session.admin, false);
  return {credentials, session, review, id:account.id};
};
const aliceAccount = await newMember('alice');
const bobAccount = await newMember('bob');
const alice = aliceAccount.session.token;
const bob = bobAccount.session.token;
await api(alice,'GET','archive?accountId=' + aliceAccount.id);
await api(alice,'GET','archive?accountId=' + bobAccount.id,undefined,403);
await api(admin.token,'GET','archive?memberId=' + aliceAccount.id,undefined,403);
await api(alice,'POST','reports',{userId:bobAccount.id,day:'2022-01-01',metrics:[]},403);
await api('invalid-session','GET','archive',undefined,401);
await api(alice,'DELETE','auth/token?accountId=' + bobAccount.id,undefined,403);
await api(alice,'POST','auth/password',{memberId:bobAccount.id},403);
await api(alice,'GET','admin/accounts',undefined,403);
await api(bob,'POST','admin/review',{id:aliceAccount.id,status:'rejected'},403);
await api('', 'GET', 'archive', undefined, 401);
const metric = value => ({name:'体重',value,unit:'kg',reference:'50~70'});
const report = (day,value) => ({day,metrics:[metric(value)]});
const get = token => api(token,'GET','archive');
// Change access on an active session; manual records and personal keys belong to the member.
const restricted = await newMember('service');
await restricted.review('service_only');
const serviceToken = (await signIn(restricted.credentials)).token;
const serviceArchive = await get(serviceToken);
assert.equal(serviceArchive.admin, false);
assert.equal(serviceArchive.platformApproved, false);
assert.deepEqual(serviceArchive.providers, []);
assert.deepEqual(serviceArchive.documentProviders, []);
assert.ok(serviceArchive.keyProviders.includes('DeepSeek') && serviceArchive.keyProviders.includes('GPT'));
await api(serviceToken,'POST','reports',report('2022-02-01','18'));
await api(serviceToken,'POST','reports',report('2022-03-01','19'));
const ownReports = (await get(serviceToken)).reports;
assert.equal(ownReports.length,2);
const unsupported = {provider:'DeepSeek',consent:true};
await api(serviceToken,'POST','summary',unsupported,403);
await api(serviceToken,'POST','trend',{...unsupported,code:ownReports[0].metrics[0].code,throughDay:'2022-03-01',scope:'metric'},403);
await api(serviceToken,'POST','import/draft',{...unsupported,text:'合成项目'},403);
await api(serviceToken,'POST','admin/review',{id:restricted.id,status:'approved'},403);
const protectedAdmin = (await api(admin.token,'GET','admin/accounts')).accounts.find(item => item.admin);
assert.ok(protectedAdmin);
await api(admin.token,'POST','admin/review',{id:protectedAdmin.id,status:'service_only'},403);
await restricted.review('approved');
assert.equal((await get(serviceToken)).platformApproved,true);
await restricted.review('service_only');
const changedPassword = password();
await api(serviceToken,'POST','auth/password',{currentPassword:restricted.credentials.password,newPassword:changedPassword});
await api(serviceToken,'GET','archive',undefined,401);
const limitedSession = await signIn({...restricted.credentials,password:changedPassword});
await restricted.review('rejected');
await api(limitedSession.token,'GET','archive',undefined,401);
await restricted.review('service_only');
await api(limitedSession.token,'GET','archive',undefined,401);
assert.equal((await get(alice)).reports.length,0,'use an empty test archive');
await api('invalid','GET','archive',undefined,401);
assert.match(await api(alice,'GET','report?id=2x',undefined,400), /报告编号/);
assert.match(await api(alice,'POST','reports',{day:'2024-01-01',metrics:'wrong type'},400), /格式/);
assert.match(await api(alice,'POST','summary',{provider:'DeepSeek',consent:1},400), /格式/);
assert.deepEqual(await api(alice,'POST','reports',report('2024-01-01','60')), {saved:true,added:1,updated:0,ignored:0});
await api(alice,'POST','reports',report('2025-01-01','62'));
await api(alice,'POST','reports',report('2025-01-01','99'),409);
const previewRows = {day:'2025-01-01',metrics:[metric('62.00'),metric('99'),{name:'合成新指标',value:'5'}]};
const preview = await api(alice,'POST','reports/preview',previewRows);
assert.deepEqual([preview.added,preview.updated,preview.ignored,preview.conflicts.length],[1,0,1,1]);
assert.equal(preview.conflicts[0].saved.value,'62');
assert.equal(preview.conflicts[0].incoming.value,'99');
assert.equal((await get(alice)).reports[0].metrics.length,1);
await api('','POST','reports/preview',previewRows,401);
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
let trendRequests = 0;
let versionedAnalyses;
let finishTrend;
let multiExpected = null;
const fitKeyword = '称量原值' + testId;
let suggestionCalls = 0;
let reorderedPasses = 0;
let documentFixture;
let documentCalls = 0;
function samplePdf(padding = 0, secondPage = false) {
  let source = '%PDF-1.4\n';
  const offsets = [0];
  const objects = ['<< /Type /Catalog /Pages 2 0 R >>', secondPage ? '<< /Type /Pages /Count 2 /Kids [3 0 R 4 0 R] >>' : '<< /Type /Pages /Count 1 /Kids [3 0 R] >>','<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] >>'];
  if (secondPage) objects.push('<< /Type /Page /Parent 2 0 R /MediaBox [0 0 123 456] >>');
  for (const body of objects) {
    offsets.push(source.length);
    source += (offsets.length - 1) + ' 0 obj\n' + body + '\nendobj\n';
  }
  source += ' '.repeat(padding);
  const xrefOffset = source.length;
  source += 'xref\n0 ' + offsets.length + '\n0000000000 65535 f \n' + offsets.slice(1).map(offset => String(offset).padStart(10,'0') + ' 00000 n \n').join('');
  return Buffer.from(source + 'trailer\n<< /Root 1 0 R /Size ' + offsets.length + ' >>\nstartxref\n' + xrefOffset + '\n%%EOF\n');
}
async function verifyIntake(token) {
  const day = '2020-06-15';
  const post = (metrics, expected=200) => api(token,'POST','reports',{day,metrics},expected);
  const saved = (added,updated,ignored) => ({saved:true,added,updated,ignored});
  const latest = async () => (await get(token)).reports.find(row=>row.day===day);
  const height = {name:'身高',value:'175',unit:'cm',reference:''};
  const weight = {name:'体重',value:'',unit:'kg',reference:''};
  assert.deepEqual(await post([{name:'  ',value:'ignored'}]),saved(0,0,0));
  assert.equal(await latest(),undefined);
  assert.deepEqual(await post([height,weight,height]),saved(2,0,1));
  assert.deepEqual(await post([{...weight,value:'65.2',reference:'50~70'}]),saved(0,1,0));
  let record = await latest();
  const revision = record.revision;
  assert.deepEqual(await post([{...height,value:'175.00'}, {...weight,value:'65.200'}]),saved(0,0,2));
  assert.equal((await latest()).revision,revision);
  const extra = {name:'合成腰围',value:'80',unit:'cm',reference:''};
  assert.match(await post([extra,{...weight,value:'66.2'}],409),/体重.*结果/);
  assert.match(await post([{...height,unit:'m'}],409),/身高.*单位/);
  assert.match(await post([{...weight,reference:'40~99'}],409),/体重.*参考值/);
  assert.equal((await latest()).revision,revision);
  assert.ok(!(await latest()).metrics.some(row=>row.name===extra.name));
  for (const invalidDay of ['2023-02-29','2024-04-31','2024-2-9','2024-01-01Z','0000-01-01','9999-12-31']) {
    assert.match(await api(token,'POST','reports',{day:invalidDay,metrics:[height]},400), /体检日期/);
  }
  assert.deepEqual(await api(token,'POST','reports',{day:'2024-02-29',metrics:[height]}),saved(1,0,0));
  const savedBatches = await Promise.all([post([extra]),post([extra]),post([{name:'合成脉搏',value:'70',unit:'次/分'}])]);
  assert.equal(savedBatches.reduce((sum,row)=>sum+row.added,0),2);
  record = await latest();
  assert.equal(record.metrics.length,4);
  assert.equal(record.metrics.find(row=>row.name==='体重').value,'65.2');
  const blankDay='2020-06-16';
  const concurrently = await Promise.all([1,2].map(() => api(token,'POST','reports',{day:blankDay,metrics:[height]})));
  assert.deepEqual(concurrently.map(row=>[row.added,row.ignored]).sort(),[[0,1],[1,0]]);
  await api(token,'POST','reports',{day:blankDay,metrics:[metric('51'),{name:'体重测定',value:'',unit:'kg'}]});
  const withBlankAlias = (await get(token)).reports.find(row => row.day === blankDay);
  assert.equal(withBlankAlias.metrics.find(row => row.name === '体重').code,'weight');
  assert.equal(withBlankAlias.metrics.find(row => row.name === '体重测定').parsed.kind,'missing');
  const editDay = '2020-06-17';
  await api(token,'POST','reports',report(editDay,'60'));
  const beforeEdit = (await get(token)).reports.find(row => row.day === editDay);
  const candidates = ['61','62'];
  const responses = await Promise.all(candidates.map(value => fetch(base + '/api/reports?id=' + beforeEdit.id,{
    method:'PUT',headers:{Authorization:'Bearer ' + token,'Content-Type':'application/json'},
    body:JSON.stringify({...report(editDay,value),revision:beforeEdit.revision})
  })));
  assert.deepEqual(responses.map(response => response.status).sort(),[200,409]);
  const winner = responses.findIndex(response => response.status === 200);
  const afterEdit = (await get(token)).reports.find(row => row.day === editDay);
  assert.equal(afterEdit.metrics[0].value,candidates[winner]);
  assert.equal(afterEdit.revision,beforeEdit.revision+1);
}
function testSql(statement) {
  return execFileSync('mysql', ['--defaults-file=' + process.env.TEST_MYSQL_DEFAULTS,
    '--socket=' + process.env.TEST_MYSQL_SOCKET, '--protocol=socket', '--batch', '--skip-column-names',
    process.env.HEALTHYKEEP_MYSQL_DATABASE], {input:statement, encoding:'utf8'}).trim();
}
async function verifyReportSources(owner, other, manager) {
  const fileApi = (token, method, path, body, mime) => fetch(base + '/api/report/source' + path, {
    method, headers: {...(token && {Authorization: 'Bearer ' + token}), ...(mime && {'Content-Type': mime})}, body,
  });
  async function upload(name, mime, data) {
    const response = await fileApi(owner, 'POST', '?name=' + encodeURIComponent(name), data, mime);
    assert.equal(response.status, 200, 'upload source');
    return response.json();
  }
  const png = fixturePng, jpeg = fixtureJpeg;
  const pdf = samplePdf();
  const file = await upload('来源.png', 'image/png', png);
  const original = '?id=' + file.sourceId;
  const thumbnail = '/thumbnail' + original;
  assert.equal(file.hasThumbnail, false);
  assert.equal(testSql('SELECT COUNT(*) FROM source_pages WHERE source_id=' + Number(file.sourceId)), '0', 'image uploads must not create PDF pages');
  assert.equal((await fileApi('', 'GET', original)).status, 401);
  assert.equal((await fileApi(other, 'GET', original)).status, 404);
  assert.equal((await fileApi(owner, 'GET', thumbnail)).status, 404);
  assert.equal((await fileApi(owner, 'PUT', thumbnail, pdf, 'image/jpeg')).status, 400);
  assert.equal((await fileApi(owner, 'PUT', thumbnail, png, 'image/png')).status, 415);
  assert.equal((await fileApi(other, 'PUT', thumbnail, jpeg, 'image/jpeg')).status, 404);
  assert.equal((await fileApi(owner, 'POST', '?name=bad.png', pdf, 'image/png')).status, 400);
  assert.deepEqual(await (await fileApi(owner, 'PUT', thumbnail, jpeg, 'image/jpeg')).json(), {saved:true});
  async function verifyFile(path, mime, bytes) {
    const response = await fileApi(owner, 'GET', path);
    assert.equal(response.status, 200);
    assert.equal(response.headers.get('content-type'), mime);
    assert.match(response.headers.get('cache-control'), /no-store/);
    assert.equal(response.headers.get('x-content-type-options'), 'nosniff');
    assert.deepEqual(Buffer.from(await response.arrayBuffer()), bytes);
  }
  await verifyFile(original, 'image/png', png);
  await verifyFile(original + '&page=1', 'image/png', png);
  assert.equal((await fileApi(owner, 'GET', original + '&page=2')).status, 404);
  assert.equal((await fileApi(other, 'GET', original + '&page=1')).status, 404);
  assert.equal(testSql('SELECT COUNT(*) FROM source_pages WHERE source_id=' + Number(file.sourceId)), '0');
  await verifyFile(thumbnail, 'image/jpeg', jpeg);
  for (const stranger of [other, manager]) {
    assert.equal((await fileApi(stranger, 'GET', original)).status, 404);
    assert.equal((await fileApi(stranger, 'GET', thumbnail)).status, 404);
    assert.equal((await fileApi(stranger, 'PUT', thumbnail, jpeg, 'image/jpeg')).status, 404);
    assert.equal((await fileApi(stranger, 'DELETE', original)).status, 404);
  }
  await verifyFile(original, 'image/png', png);
  const maxBytes = 8 * 1024 * 1024;
  const largePdf = samplePdf(2 * maxBytes - samplePdf(maxBytes).length);
  assert.equal(largePdf.length, maxBytes);
  const largeFile = await upload('上限.pdf', 'application/pdf', largePdf);
  await verifyFile('?id=' + largeFile.sourceId, 'application/pdf', largePdf);
  await fileApi(owner, 'DELETE', '?id=' + largeFile.sourceId);
  const duplicate = await upload('第二个名字.png', 'image/png', png);
  assert.notEqual(duplicate.sourceId, file.sourceId);
  assert.equal(duplicate.hasThumbnail, true);
  assert.deepEqual(await (await fileApi(owner, 'DELETE', '?id=' + duplicate.sourceId)).json(), {deleted:true});
  await verifyFile(original, 'image/png', png);
  const document = await upload('来源.png', 'application/pdf', pdf);
  assert.equal(document.hasThumbnail, false);
  await verifyFile('?id=' + document.sourceId, 'application/pdf', pdf);
  const pagePath = '?id=' + document.sourceId + '&page=1';
  for (const attempt of [1,2]) {
    const slice = await fileApi(owner, 'GET', pagePath);
    assert.equal(slice.status,200);
    assert.match(Buffer.from(await slice.arrayBuffer()).toString('latin1'), /^%PDF-/);
  }
  for (const stranger of [manager, other]) assert.equal((await fileApi(stranger,'GET',pagePath)).status,404);
  assert.equal((await fileApi('', 'GET', pagePath)).status,401);
  assert.equal((await fileApi(owner,'GET',pagePath.replace('page=1','page=2'))).status,422);
  const brokenName = 'broken-pdf-' + testId + '.pdf';
  const invalidPdf = Buffer.from('%PDF-1.7\n% synthetic truncated document\n');
  const malformed = await fileApi(owner, 'POST', '?name=' + encodeURIComponent(brokenName), invalidPdf, 'application/pdf');
  assert.equal(malformed.status, 422, 'invalid PDF must fail staging');
  assert.equal(testSql("SELECT COUNT(*) FROM report_sources WHERE file_name='" + brokenName + "'"), '0', 'failed staging must not leave a source');
  const brokenHash = createHash('sha256').update(invalidPdf).digest('hex');
  assert.equal(testSql("SELECT COUNT(*) FROM source_files WHERE sha256='" + brokenHash + "'"), '0', 'failed staging must not leave a source file');
  const bookPdf = samplePdf(0,true);
  // New clients submit the original and individual pages before the source is published.
  const stagedResponse = await fileApi(owner, 'POST', '?name=staged-pages.pdf&pages=2', bookPdf, 'application/pdf');
  assert.equal(stagedResponse.status, 200);
  const staged = await stagedResponse.json();
  const stagedId = Number(staged.sourceId);
  assert.ok(Number.isSafeInteger(stagedId) && stagedId > 0);
  const stagedPath = '?id=' + stagedId;
  const pageOne = samplePdf(10), pageTwo = samplePdf(20);
  assert.ok([404,409].includes((await fileApi(owner,'GET',stagedPath)).status), 'incomplete original must not be visible');
  assert.ok([404,409].includes((await fileApi(owner,'GET',stagedPath + '&page=1')).status), 'incomplete pages must not be visible');
  await api(owner, 'POST', 'reports', {day:'2022-10-17', metrics:[{name:'合成项目',value:'1',sourceId:stagedId}]}, 409);
  const incompleteRecognition = await fetch(base + '/api/import/draft?provider=GPT&consent=true&id=' + stagedId, {
    method:'POST', headers:{Authorization:'Bearer ' + owner, 'Content-Type':'application/pdf'}
  });
  assert.ok([404,409].includes(incompleteRecognition.status), 'incomplete source must not be recognized');
  assert.equal((await fileApi(other,'PUT',stagedPath + '&page=1',pageOne,'application/pdf')).status,404);
  const putPage = (number, bytes) => fileApi(owner,'PUT',stagedPath + '&page=' + number,bytes,'application/pdf');
  assert.deepEqual(await (await putPage(2,pageTwo)).json(), {saved:true});
  assert.deepEqual(await (await putPage(2,pageTwo)).json(), {saved:true});
  assert.equal((await putPage(2,samplePdf(21))).status,409, 'different retry must not overwrite a staged page');
  assert.ok([404,409].includes((await fileApi(owner,'GET',stagedPath)).status), 'partially staged source must not be visible');
  assert.deepEqual(await (await putPage(1,pageOne)).json(), {saved:true});
  assert.equal(testSql('SELECT page_number FROM source_pages WHERE source_id=' + stagedId + ' ORDER BY page_number'), '1\n2');
  await verifyFile(stagedPath, 'application/pdf', bookPdf);
  await verifyFile(stagedPath + '&page=1', 'application/pdf', pageOne);
  await verifyFile(stagedPath + '&page=2', 'application/pdf', pageTwo);
  assert.deepEqual(await (await fileApi(owner,'DELETE',stagedPath)).json(), {deleted:true});
  assert.equal(testSql('SELECT COUNT(*) FROM source_pages WHERE source_id=' + stagedId), '0');
  const book = await upload('两页.pdf','application/pdf',bookPdf);
  const bookId = Number(book.sourceId);
  assert.ok(Number.isSafeInteger(bookId) && bookId > 0);
  const pagesBeforeRead = testSql('SELECT page_number FROM source_pages WHERE source_id=' + bookId + ' ORDER BY page_number');
  assert.equal(pagesBeforeRead, '1\n2', 'all PDF pages must be persisted before the first page request');
  await verifyFile('?id=' + bookId, 'application/pdf', bookPdf);
  const firstStored = await fileApi(owner,'GET','?id=' + bookId + '&page=1');
  assert.equal(firstStored.status,200);
  assert.match(Buffer.from(await firstStored.arrayBuffer()).toString('latin1'), /\/MediaBox\s*\[\s*0 0 100 100\s*\]/);
  // Replace one cached page with a different, valid synthetic PDF. Reading it back
  // proves that GET uses the persisted page instead of splitting the original again.
  const cachedSentinel = samplePdf(41);
  testSql("UPDATE source_pages SET document=X'" + cachedSentinel.toString('hex') + "' WHERE source_id=" + bookId + ' AND page_number=2');
  const cached = await fileApi(owner,'GET','?id=' + bookId + '&page=2');
  assert.equal(cached.status,200);
  assert.deepEqual(Buffer.from(await cached.arrayBuffer()), cachedSentinel, 'page read must use persisted bytes');
  assert.equal(testSql('SELECT HEX(document) FROM source_pages WHERE source_id=' + bookId + ' AND page_number=2').toLowerCase(), cachedSentinel.toString('hex'));
  // A second staged copy preserves an unmodified second-page extraction check.
  const originalBook = await upload('两页副本.pdf','application/pdf',bookPdf);
  const secondPage = await fileApi(owner,'GET','?id=' + originalBook.sourceId + '&page=2');
  assert.equal(secondPage.status,200);
  const storedPage = Buffer.from(await secondPage.arrayBuffer()).toString('latin1');
  assert.match(storedPage,/\/MediaBox\s*\[\s*0 0 123 456\s*\]/);
  assert.doesNotMatch(storedPage,/0 0 100 100/);
  assert.equal((await fileApi(other,'DELETE','?id=' + bookId)).status,404);
  assert.equal(testSql('SELECT COUNT(*) FROM source_pages WHERE source_id=' + bookId), '2');
  assert.deepEqual(await (await fileApi(owner,'DELETE','?id=' + bookId)).json(), {deleted:true});
  assert.equal((await fileApi(owner,'GET','?id=' + bookId + '&page=2')).status,404);
  assert.equal(testSql('SELECT COUNT(*) FROM source_pages WHERE source_id=' + bookId), '0', 'deleted source must not leave pages');
  await fileApi(owner,'DELETE','?id=' + originalBook.sourceId);
  const hash = createHash('sha256').update(samplePdf(73)).digest('hex');
  const match = '/match?sha256=' + hash;
  assert.equal((await fileApi('', 'GET', match)).status,401);
  assert.equal((await fileApi(owner,'GET','/match?sha256=invalid')).status,400);
  const matchedPdf = await upload('别名.pdf','application/pdf',samplePdf(73));
  const reuse = '/reuse?sha256=' + hash + '&id=' + matchedPdf.sourceId;
  assert.equal((await (await fileApi(owner,'GET',match)).json()).sourceId,matchedPdf.sourceId);
  for (const stranger of [manager, other]) {
    assert.equal((await (await fileApi(stranger,'GET',match)).json()).sourceId,0);
    assert.equal((await fileApi(stranger,'POST',reuse)).status,404);
  }
  const removed = await (await fileApi(owner,'POST',reuse)).json();
  assert.equal((await fileApi(owner,'DELETE','?id=' + removed.sourceId)).status,200);
  assert.equal((await fileApi(owner,'POST','/reuse?sha256=' + hash + '&id=' + removed.sourceId)).status,404);
  const repeated = await (await fileApi(owner,'POST',reuse)).json();
  assert.ok(repeated.sourceId > 0 && repeated.sourceId !== matchedPdf.sourceId);
  assert.equal(testSql('SELECT COUNT(DISTINCT file_id) FROM report_sources WHERE id IN (' + [matchedPdf.sourceId,repeated.sourceId].join(',') + ')'),'1');
  const repeatedDay = '2001-01-23';
  await api(owner,'POST','reports',{day:repeatedDay,metrics:[
    {...metric('1'),name:'合成甲',sourceId:matchedPdf.sourceId}, {...metric('2'),name:'合成乙',sourceId:repeated.sourceId},
  ]});
  const merged = (await get(owner)).reports.find(report=>report.day===repeatedDay);
  assert.equal(merged.sources.length,2);
  assert.ok(merged.sources[0].fileId > 0);
  assert.equal(merged.sources[0].fileId,merged.sources[1].fileId);
  assert.deepEqual(merged.metrics.map(m => m.sourceId).sort(),[matchedPdf.sourceId,repeated.sourceId].sort());
  assert.equal((await fileApi(owner,'GET','?id='+repeated.sourceId+'&page=1')).status,200);
  const scopeName = '女项' + testId;
  const standard = {group: '隔离测试', name:scopeName, policy:'numeric', units:['kg'], sexScope:'female', isPrivate:true};
  const catalog = await api(manager, 'POST', 'admin/standards', standard);
  const scopeCode = catalog.standards.find(row => row.name === scopeName).code;
  const privacy = async () => (await api(owner,'GET','standards?sex=female')).standards.find(row => row.code === scopeCode).isPrivate;
  assert.equal(await privacy(),true);
  await api(owner,'POST','admin/standards',{code:scopeCode,isPrivate:false},403);
  await api(manager,'POST','admin/standards',{code:scopeCode,isPrivate:'false'},400);
  await api(manager,'POST','admin/standards',{code:scopeCode,keywords:['模拟私项别名']});
  assert.equal(await privacy(),true);
  const names = async path => (await api(owner, 'GET', path)).standards.map(row => row.name);
  assert.ok(!(await names('standards')).includes(scopeName));
  assert.ok(!(await names('standards?sex=male')).includes(scopeName));
  assert.ok((await names('standards?sex=female')).includes(scopeName));
  await api(owner,'GET','standards?sex=invalid',undefined,400);
  const maleStandard = catalog.standards.find(row => row.sexScope === 'male');
  assert.ok(maleStandard);
  const maleDay = '2021-02-02';
  await api(owner,'POST','reports',{day:maleDay,sex:'male',metrics:[
    {...metric('1'),name:maleStandard.name}, metric('50'),
  ]});
  const date = '2021-02-03';
  const input = {day:date, sex:'male', metrics:[
    {...metric('11'),name:'合成一',sourceId:file.sourceId},
    {...metric('12'),name:scopeName,sourceId:file.sourceId},
    {...metric('13'),name:'合成二',sourceId:file.sourceId},
    {...metric('14'),name:'合成三',sourceId:document.sourceId},
    metric('51'),
  ]};
  await api(other, 'POST', 'reports', input, 409);
  assert.ok(!(await get(other)).reports.some(row => row.day === date));
  await api(owner, 'POST', 'reports', {...input,sex:'invalid'},400);
  await api(owner, 'POST', 'reports', input);
  const loadReport = async () => (await get(owner)).reports.find(row=>row.day===date);
  let saved = await loadReport();
  const path = 'reports?id=' + saved.id;
  assert.equal(saved.sex, 'male');
  assert.ok(!saved.metrics.some(row => row.name === scopeName));
  assert.equal(saved.sources.find(row => row.id === file.sourceId).metricCount, 3);
  assert.deepEqual(saved.sources.map(row => row.id).sort((a,b)=>a-b), [file.sourceId, document.sourceId].sort((a,b)=>a-b));
  assert.equal((await fileApi(owner, 'DELETE', original)).status, 404);
  function writable(row) {
    const {name,value,unit,reference,sourceId} = row;
    return {name,value,unit,reference,sourceId};
  }
  // A visible-only edit must preserve the hidden physical row and both source files.
  await api(owner,'PUT',path,{day:date,sex:saved.sex,revision:saved.revision,visibilityVersion:saved.visibilityVersion,metrics:saved.metrics.map(writable)});
  saved = await loadReport();
  assert.equal(saved.sex,'male');
  assert.equal(saved.metrics.find(row=>row.name==='合成三').sourceId,document.sourceId);
  const changeSex = async sex => {
    await api(owner,'PUT',path,{day:date,sex,revision:saved.revision,visibilityVersion:saved.visibilityVersion,metrics:saved.metrics.map(writable)});
    saved = await loadReport();
  };
  await changeSex('female');
  assert.deepEqual(saved.metrics.map(row=>row.name),input.metrics.map(row=>row.name));
  assert.equal(saved.metrics.find(row=>row.name===scopeName).sourceId,file.sourceId);
  assert.equal(saved.metrics.find(row=>row.name===scopeName).sexRestricted,true);
  assert.equal(saved.metrics.find(row=>row.name===scopeName).isPrivate,true);
  assert.equal(saved.metrics.find(row=>row.name==='体重').sexRestricted,false);
  const femaleView = await api(owner,'GET','report?id='+saved.id);
  assert.equal(femaleView.sex,'female');
  assert.equal(femaleView.rows.find(row=>row.name===scopeName).isPrivate,true);
  await api(manager,'POST','admin/standards',{code:scopeCode,isPrivate:false});
  assert.equal(await privacy(),false);
  assert.equal((await api(owner,'GET','report?id='+saved.id)).rows.find(row=>row.name===scopeName).isPrivate,false);
  assert.ok(!femaleView.rows.some(row=>row.name===maleStandard.name));
  assert.equal(femaleView.rows.find(row=>row.name==='体重').delta,'+1');
  await changeSex('male');
  const stale = saved;
  await api(manager,'POST','admin/standards',{code:scopeCode,sexScope:'all'});
  await api(owner,'PUT',path,{day:date,revision:stale.revision,visibilityVersion:stale.visibilityVersion,metrics:stale.metrics.map(writable)},409);
  saved = await loadReport();
  assert.ok(saved.metrics.some(row => row.name === scopeName));
  await api(manager,'POST','admin/standards',{code:scopeCode,sexScope:'female'});
  saved = await loadReport();
  const retained = saved.metrics.filter(row=>row.sourceId!==file.sourceId).map(row => ({...writable(row),sourceId:row.sourceId}));
  const removal = {day:date,sex:'male',metrics:retained,removeSourceIds:[file.sourceId],revision:saved.revision,visibilityVersion:saved.visibilityVersion};
  await api(owner,'PUT',path,{...removal,revision:saved.revision-1},409);
  await verifyFile(original, 'image/png', png);
  await api(owner,'PUT',path,removal);
  saved = await loadReport();
  assert.deepEqual(saved.metrics.map(row=>row.name),['合成三','体重']);
  assert.deepEqual(saved.sources.map(row=>row.id),[document.sourceId]);
  assert.equal((await fileApi(owner,'GET',original)).status,404);
  assert.equal((await fileApi(owner,'GET',thumbnail)).status,404);
  await changeSex('female');
  assert.deepEqual(saved.metrics.map(row=>row.name),['合成三','体重']);
  await verifyFile('?id=' + document.sourceId, 'application/pdf', pdf);
  await api(owner,'DELETE',path,{revision:saved.revision});
  assert.equal((await fileApi(owner,'GET','?id=' + document.sourceId)).status,404);
}
async function sendDocument(data, mime, consent = true) {
  return fetch(base + '/api/import/draft?provider=GPT&consent=' + consent, {
    method: 'POST', headers:{Authorization:'Bearer ' + bob, 'Content-Type':mime}, body:data,
  });
}
const fixturePng = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jXKkAAAAASUVORK5CYII=', 'base64');
const fixtureJpeg = Buffer.from('/9j/4AAQSkZJRgABAQEAYABgAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAABAAEDASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwD5/ooooA//2Q==', 'base64');
const nativeCalls = [];
let nativePdf;
const parallelPdf = samplePdf(7);
const parallelFileData = 'data:application/pdf;base64,' + parallelPdf.toString('base64');
let parallelCalls = 0, releaseImports;
const importGate = new Promise(resolve => { releaseImports = resolve; });
let photoInputs;
async function verifyAnalysisVersions() {
  const {session} = await newMember('versions');
  const owner = session.token;
  await api(owner,'POST','reports',report('2023-01-01','60'));
  await api(owner,'POST','reports',report('2024-01-01','61'));
  const latestReport = (await get(owner)).reports[0];
  versionedAnalyses = [];
  const versions = {};
  try {
    for (const path of ['summary','trend']) {
      const selection = {provider:'DeepSeek'};
      if (path === 'trend') Object.assign(selection,{code:latestReport.metrics[0].code, throughDay:latestReport.day, scope:'metric'});
      const probe = () => api(owner,'POST',path + '/history',selection);
      const detail = id => api(owner,'GET','analysis/detail?id=' + id);
      const before = versionedAnalyses.length;
      assert.equal((await probe()).cached,false);
      assert.equal(versionedAnalyses.length,before);
      const first = await api(owner,'POST',path,{...selection,consent:true});
      assert.ok(first.historyId > 0 && !first.cached);
      const match = await probe();
      assert.equal(match.cached,true);
      assert.equal(match.historyId,first.historyId);
      assert.ok(!match.summary);
      await api(owner,'POST',path,{...selection,regenerate:true},400);
      assert.equal((await api(owner,'POST',path,{...selection,consent:true})).summary,first.summary);
      assert.equal(versionedAnalyses.length,before+1);
      const second = await api(owner,'POST',path,{...selection,consent:true,regenerate:true});
      assert.equal(second.cached,false);
      assert.ok(second.historyId > first.historyId);
      assert.notEqual(first.summary,second.summary);
      versions[path] = {first, second, selection};
      assert.equal((await detail(first.historyId)).summary,first.summary);
      assert.equal((await detail(second.historyId)).summary,second.summary);
      assert.equal((await probe()).historyId,second.historyId);
      assert.equal((await api(owner,'POST',path,{...selection,consent:true})).summary,second.summary);
      await api(bob,'GET','analysis/detail?id='+second.historyId,undefined,404);
      if (path === 'trend') {
        const otherDay = await api(owner,'POST','trend/history',{...selection,throughDay:'2024-01-02'});
        assert.equal(otherDay.cached,false);
      }
      assert.equal(versionedAnalyses.length,before+2);
    }
    const selection = {provider:'DeepSeek',consent:true,regenerate:true};
    const last = await api(owner,'POST','summary',selection);
    await api(owner,'POST','summary',selection,429);
    assert.equal((await api(owner,'POST','summary/history',{provider:'DeepSeek'})).historyId,last.historyId);
    assert.equal((await api(owner,'GET','analysis/history')).total,5);
    assert.equal(versionedAnalyses.length,5);
    await api(owner,'POST','reports',report('2025-01-01','62'));
    const unrelated = (await get(owner)).reports[0];
    await api(owner,'DELETE','reports?id='+unrelated.id,{revision:unrelated.revision});
    assert.equal((await api(owner,'GET','analysis/detail?id='+last.historyId)).summary,last.summary);
    const history = () => api(owner,'GET','analysis/history');
    const remove = (token,id,status=200) => api(token,'DELETE','analysis/history?id=' + id,undefined,status);
    await remove(bob,last.historyId,404);
    assert.equal((await history()).total,5);
    await api('','DELETE','analysis/history?id=' + last.historyId,undefined,401);
    await remove(owner,'invalid',400);
    assert.deepEqual(await remove(owner,versions.summary.first.historyId),{deleted:true});
    await api(owner,'GET','analysis/detail?id='+versions.summary.first.historyId,undefined,404);
    await remove(owner,versions.summary.first.historyId,404);
    assert.equal((await history()).total,4);
    assert.equal((await api(owner,'POST','summary/history',{provider:'DeepSeek'})).historyId,last.historyId);
    assert.equal((await api(owner,'POST','summary',{provider:'DeepSeek',consent:true})).summary,last.summary);
    assert.deepEqual(await remove(owner,last.historyId),{deleted:true});
    assert.equal((await history()).total,3);
    assert.equal((await api(owner,'POST','summary/history',{provider:'DeepSeek'})).cached,false);
    assert.equal((await api(owner,'GET','analysis/detail?id='+versions.summary.second.historyId)).summary,versions.summary.second.summary);
    const trendProbe = () => api(owner,'POST','trend/history',versions.trend.selection);
    assert.deepEqual(await remove(owner,versions.trend.second.historyId),{deleted:true});
    assert.equal((await history()).total,2);
    assert.equal((await trendProbe()).historyId,versions.trend.first.historyId);
    assert.equal((await api(owner,'POST','trend',{...versions.trend.selection,consent:true})).summary,versions.trend.first.summary);
    assert.deepEqual(await remove(owner,versions.trend.first.historyId),{deleted:true});
    assert.equal((await trendProbe()).cached,false);
    assert.equal((await history()).total,1);
    await api(owner,'DELETE','reports?id='+latestReport.id,{revision:latestReport.revision});
    await api(owner,'GET','analysis/detail?id='+versions.summary.second.historyId,undefined,404);
    const empty = await history();
    assert.equal(empty.total,0);
    assert.deepEqual(empty.entries,[]);
    assert.equal(versionedAnalyses.length,5,'cache checks must not call the model');
  } finally { versionedAnalyses = undefined; }
}

async function verifyPhotoDrafts() {
  const {session} = await newMember('photobatch');
  const {session: other} = await newMember('photoneighbor');
  const auth = {Authorization:'Bearer ' + session.token};
  const ids = [];
  for (const name of ['fixture-original.png', 'fixture-copy.png']) {
    const response = await fetch(base + '/api/report/source?name=' + name, {method:'POST',
      headers:{...auth,'Content-Type':'image/png'}, body:fixturePng});
    assert.equal(response.status,200);
    ids.push((await response.json()).sourceId);
  }
  const recognize = (id, mime, body, token = session.token) => fetch(base + '/api/import/draft?provider=GPT&consent=true&id=' + id,
    {method:'POST', headers:{Authorization:'Bearer ' + token,'Content-Type':mime}, body});
  photoInputs = [];
  try {
    assert.equal((await recognize(ids[0],'image/png',undefined,other.token)).status,404);
    assert.equal((await recognize(ids[0],'application/pdf',parallelPdf)).status,415);
    assert.deepEqual(photoInputs,[]);
    for (const [index, id] of ids.entries()) {
      const response = index === 0 ? await recognize(id,'image/png') : await recognize(id,'image/jpeg',fixtureJpeg);
      assert.equal(response.status,200);
      const draft = await response.json();
      assert.equal(draft.attempts,2);
      const pending = await api(session.token,'GET','import/pending?id=' + id);
      assert.equal(pending.metrics[0].sourcePage,1);
      await api(other.token,'GET','import/pending?id=' + id,undefined,404);
    }
    const original = 'data:image/png;base64,' + fixturePng.toString('base64');
    const copy = 'data:image/jpeg;base64,' + fixtureJpeg.toString('base64');
    assert.deepEqual(photoInputs,[original,original,copy,copy]);
    const pending = await api(session.token,'GET','import/pending');
    assert.deepEqual(pending.sources.map(row=>[row.id,row.mimeType]).sort(),ids.map(id=>[id,'image/png']).sort());
    await api(session.token,'POST','reports',{day:'2020-01-02',metrics:[{...metric('62'),sourceId:ids[1],sourcePage:1}],confirmDraftIds:[ids[1]]});
    const stored = await fetch(base + '/api/report/source?id=' + ids[1],{headers:auth});
    assert.equal(stored.headers.get('content-type'),'image/png');
    assert.deepEqual(Buffer.from(await stored.arrayBuffer()),fixturePng);
    await api(other.token,'DELETE','import/pending',{sourceIds:[ids[0]]},404);
    await api(session.token,'DELETE','import/pending',{sourceIds:[ids[0]]});
    assert.deepEqual((await api(session.token,'GET','import/pending')).sources,[]);
  } finally { photoInputs = undefined; }
}
async function verifyParallelImports() {
  const {session} = await newMember('parallel');
  const headers = {Authorization:'Bearer ' + session.token,'Content-Type':'application/pdf'};
  const archive = await api(session.token,'GET','archive');
  assert.equal(archive.importConcurrency,3);
  const sources = [];
  for (let index = 0; index < 9; ++index) {
    const source = await fetch(base + '/api/report/source?name=fixture-' + index + '.pdf', {method:'POST',headers,body:parallelPdf});
    assert.equal(source.status,200);
    sources.push((await source.json()).sourceId);
  }
  const recognize = source => fetch(base + '/api/import/draft?provider=GPT&consent=true&id=' + source, {method:'POST',headers});
  const first = Promise.all(sources.slice(0,3).map(recognize));
  try {
    const deadline = Date.now() + 6000;
    while (parallelCalls < 6 && Date.now() < deadline) await delay(25);
    assert.equal(parallelCalls,6,'both passes of each of three files must arrive before any response');
    const busy = await recognize(sources[3]);
    assert.equal(busy.status,503);
    assert.equal(busy.headers.get('x-healthykeep-import-busy'),'1');
    assert.ok(Number(busy.headers.get('retry-after')) > 0);
    assert.equal((await recognize(sources[0])).status,409);
  } finally { releaseImports(); }
  for (const response of await first) {
    assert.equal(response.status,200);
    assert.equal((await response.json()).attempts,2);
  }
  const pending = await api(session.token,'GET','import/pending');
  assert.deepEqual(pending.sources.map(item => item.id).sort(),sources.slice(0,3).sort());
  for (const source of sources.slice(3,5)) assert.equal((await recognize(source)).status,200);
  assert.equal(parallelCalls,10,'busy and duplicate requests must not consume the platform quota');
  const nearLimit = await Promise.all(sources.slice(5,8).map(recognize));
  assert.ok(nearLimit.every(response => [200,429].includes(response.status)));
  assert.ok(nearLimit.some(response => response.status === 429));
  const exhausted = await recognize(sources[8]);
  assert.equal(exhausted.status,429);
  assert.equal(exhausted.headers.get('x-healthykeep-import-busy'),null);
  assert.equal(parallelCalls,12);
}
const relay=https.createServer({key:readFileSync(process.env.TEST_TLS_KEY),cert:readFileSync(process.env.NODE_EXTRA_CA_CERTS)},async(req,res)=>{
  const chunks=[];
  for await (const chunk of req) chunks.push(chunk);
  assert.ok(req.headers.authorization === 'Bearer ' + gatewayKey, 'unexpected platform authorization');
  const bytes = Buffer.concat(chunks);
  let parsed;
  if (req.url === '/v1/chat/completions') parsed = JSON.parse(bytes);
  const nativeChat = parsed?.messages?.[1]?.content?.some?.(part => part.type === 'file' && part.file_id);
  if (req.url.startsWith('/deepseek/') || nativeChat) {
    nativeCalls.push(req.method + ' ' + req.url);
    res.setHeader('Content-Type','application/json');
    if (req.url === '/deepseek/files' && req.method === 'POST') {
      const form = await new Response(bytes,{headers:{'Content-Type':req.headers['content-type']}}).formData();
      assert.ok(Buffer.from(await form.get('file').arrayBuffer()).equals(nativePdf));
      assert.equal(form.get('purpose'),'rich_layout_recognition');
      return res.end(JSON.stringify({id:'file-platform-fixture'}));
    }
    if (req.method === 'DELETE') {
      assert.equal(bytes.length,0);
      assert.equal(req.url,'/deepseek/files/file-platform-fixture');
      return res.end('{}');
    }
    assert.equal(req.url,'/v1/chat/completions');
    const input = parsed;
    assert.equal(input.model,'deepseek-flash');
    assert.deepEqual(input.messages[1].content[0],{type:'file',file_id:'file-platform-fixture'});
    const content = JSON.stringify({day:'2025-01-01',sex:'unknown',metrics:[metric('62')]});
    return res.end(JSON.stringify({choices:[{message:{content}}]}));
  }
  const request=parsed;
  assert.equal(req.url,'/v1/chat/completions');
  const instruction = request.messages[0].content;
  const reviewing = instruction === prompts.transcription + '\n' + prompts.conflictReview;
  const importing = reviewing || instruction === prompts.transcription;
  assert.ok(importing || [prompts.standardMatching,prompts.summary,prompts.trend].includes(instruction));
  const payload = request.messages[1].content;
  if (versionedAnalyses && [prompts.summary,prompts.trend].includes(instruction)) {
    versionedAnalyses.push(instruction === prompts.trend ? 'trend' : 'summary');
    const content = '虚构分析版本 ' + versionedAnalyses.length;
    res.setHeader('Content-Type','application/json');
    return res.end(JSON.stringify({choices:[{message:{content}}]}));
  }
  if (photoInputs && importing && Array.isArray(payload)) {
    photoInputs.push(payload.find(part => part.type === 'image_url')?.image_url.url);
    const content = JSON.stringify({day:'2020-01-02',sex:'unknown',metrics:[metric('62')]});
    res.setHeader('Content-Type','application/json');
    return res.end(JSON.stringify({choices:[{message:{content}}]}));
  }
  if (importing && Array.isArray(payload) && payload.some(part => part.file?.file_data === parallelFileData)) {
    ++parallelCalls;
    await importGate;
    const content = JSON.stringify({day:'2025-01-01',sex:'unknown',metrics:[metric('62')]});
    res.setHeader('Content-Type','application/json');
    return res.end(JSON.stringify({choices:[{message:{content}}]}));
  }
  if (reviewing) {
    const input = request.messages[1].content;
    const review = JSON.parse(Array.isArray(input) ? input.find(part=>part.type==='text').text : input);
    assert.ok(review.conflictFields.includes('体重') || review.conflictFields.includes('体检人性别'));
    if (review.source === '合成报告') assert.ok(review.conflictFields.includes('体检人性别'));
  }
  if (importing && request.messages[1].content === '合成同名顺序') {
    const duplicate = value => ({...metric(value),name:'同一原名',sourcePage:Number(value)});
    const unique = name => ({...metric('1'),name});
    const duplicates = [duplicate('1'),duplicate('2')];
    const uniqueRows = [unique('合成 A'),unique('合成 B')];
    uniqueRows[0].sourcePage = reorderedPasses === 0 ? 1 : 2;
    reorderedPasses++;
    const metrics = reorderedPasses===1 ? [...duplicates,...uniqueRows] : [...uniqueRows,...duplicates.reverse()];
    res.setHeader('Content-Type','application/json');
    res.end(JSON.stringify({choices:[{message:{content:JSON.stringify({day:'2025-01-01',sex:'unknown',metrics})}}]}));
    return;
  }
  if (instruction === prompts.standardMatching) {
    const facts = JSON.parse(request.messages[1].content);
    assert.deepEqual(Object.keys(facts).sort(), ['keyword','sex','standards','unit']);
    assert.equal(facts.sex, 'female');
    assert.ok(facts.standards.every(row => ['all','female'].includes(row.sexScope)));
    assert.ok(facts.standards.find(row => row.code === current.metrics[0].code));
    assert.equal(facts.unit,'kg');
    suggestionCalls++;
    const suggestion = {code:facts.keyword === fitKeyword ? current.metrics[0].code : '',group:'合成分组',name:'合成标签',keyword:facts.keyword,sexScope:'female',isPrivate:true};
    if (facts.keyword === '合成缺少标记') delete suggestion.isPrivate;
    if (facts.keyword === '合成错误类型') suggestion.isPrivate = 'true';
    res.setHeader('Content-Type','application/json');
    res.end(JSON.stringify({choices:[{message:{content:JSON.stringify(suggestion)}}]}));
    return;
  }
  if (instruction === prompts.trend) {
    const facts = JSON.parse(request.messages[1].content);
    if (facts.scope) {
      const received = facts.reports.map(report => [report.day, report.metrics.map(item => item.name).sort()]);
      const selected = facts.scope === "source" ? ["同源白细胞","目标计数"] : ["同源白细胞","手录指标","目标计数","第二页"];
      const expected = [["2023-11-26",selected.sort()]];
      assert.deepEqual(received, multiExpected || expected);
      for (const report of facts.reports) {
        assert.deepEqual(Object.keys(report).sort(), ["day","metrics"]);
        for (const row of report.metrics) assert.deepEqual(Object.keys(row).sort(), ["name","reference","unit","value"]);
      }
      assert.equal(facts.observations.length, 2);
    } else assert.deepEqual(facts, {name:'体重', observations:[
      {day:'2024-01-01',value:'60',unit:'kg',reference:'50~70'},
      {day:'2025-01-01',value:'61',unit:'kg',reference:'50~70'},
    ]});
    trendRequests++;
    if (request.stream) {
      res.writeHead(200, {"Content-Type":"text/event-stream"});
      res.write('data: {"choices":[{"delta":{"reasoning_content":"private-progress-fixture"}}]}\n\n');
      await new Promise(resolve => { finishTrend = resolve; });
      res.end('data: {"choices":[{"delta":{"content":"合成分析"}}]}\n\ndata: [DONE]\n\n');
      return;
    }
  }
  const part = request.messages[1].content;
  let weight = '62';
  if (Array.isArray(part)) {
    assert.ok(documentFixture);
    const isPdf = documentFixture.mime === 'application/pdf';
    const [file] = part.filter(item => item.type === (isPdf ? 'file' : 'image_url'));
    if (isPdf) assert.equal(file.file.filename, 'report.pdf');
    const url = isPdf ? file.file.file_data : file.image_url.url;
    assert.ok(url.startsWith('data:' + documentFixture.mime + ';base64,'));
    assert.ok(Buffer.from(url.split(',')[1], 'base64').equals(documentFixture.data));
    documentCalls++;
    if (documentFixture.disagree) weight = String(60 + documentCalls);
    else if (documentCalls === 2 && documentFixture.retry) weight = '63';
  } else if (importing) {
    calls++;
    weight=allDisagree?String(60+calls):calls===2?'63':'62';
  }
  assert.ok(!JSON.stringify(request.messages).includes('合成身份甲'));
  assert.ok(!JSON.stringify(request.messages).includes('合成单位乙'));
  if (instruction === prompts.summary) {
    const facts = JSON.parse(request.messages[1].content);
    for (const item of facts.comparison) {
      assert.deepEqual(Object.keys(item).sort(), ['current','name','previous']);
      for (const field of [item.current,item.previous].filter(Boolean)) {
        assert.deepEqual(Object.keys(field).sort(), ['reference','unit','value']);
      }
    }
  }
  const recognizedSex = !Array.isArray(part) && calls === 2 ? 'male' : 'female';
  const recognized = {...report('2025-01-01',weight), sex: recognizedSex};
  if (importing && !Array.isArray(part) && !reviewing) {
    recognized.metrics.push({name:'合成复核保留项',value:'7',unit:'',reference:''});
  }
  const content=importing?JSON.stringify(recognized):'合成摘要';
  res.setHeader('Content-Type','application/json');
  res.end(JSON.stringify({choices:[{message:{content}}]}));
});
await new Promise(resolve=>relay.listen(Number(process.env.TEST_RELAY_PORT||18400),'127.0.0.1',resolve));
try {
  await verifyParallelImports();
  await verifyPhotoDrafts();
  await verifyAnalysisVersions();
  const selector={provider:'DeepSeek',consent:true};
  const draft=await api(alice,'POST','import/draft',{...selector,text:'姓 名：\n合成身份甲\n工作单位：合成单位乙\n合成报告'});
  assert.equal(draft.attempts,3);
  assert.equal(draft.sex,'female');
  assert.equal(draft.metrics.find(row=>row.name==='体重').value,'62');
  assert.equal(draft.metrics.find(row=>row.name==='合成复核保留项').value,'7');
  assert.equal((await api(alice,'POST','summary',selector)).cached,false);
  assert.equal((await api(alice,'POST','summary',selector)).cached,true);
  const trend = {...selector, code:current.metrics[0].code, throughDay:current.day};
  await api(alice,'POST','reports',report('2025-06-01','63'));
  await api(alice,'POST','trend',{...trend,consent:false},400);
  await api(alice,'POST','trend',{...trend,throughDay:'2024-01-01'},400);
  await api(bob,'POST','trend',trend,400);
  await api('', 'POST','trend',trend,401);
  assert.equal((await api(alice,'POST','trend',trend)).cached,false);
  assert.equal((await api(alice,'POST','trend',trend)).cached,true);
  assert.equal(trendRequests,1);
  const contextToken = (await newMember("context")).session.token;
  const upload = await fetch(base + "/api/report/source?name=blood.pdf", {method:"POST",
    headers:{Authorization:"Bearer " + contextToken,"Content-Type":"application/pdf"},body:samplePdf()});
  assert.equal(upload.status,200);
  const {sourceId} = await upload.json();
  const count = value => ({name:"目标计数", value, unit:"10^9/L", reference:"1.8—6.3"});
  async function anotherSource(name) {
    const response = await fetch(base + "/api/report/source?name=" + name, {method:"POST",
      headers:{Authorization:"Bearer " + contextToken,"Content-Type":"application/pdf"},body:samplePdf()});
    assert.equal(response.status,200);
    return (await response.json()).sourceId;
  }
  const oldFile = await anotherSource("older.pdf"), secondPage = await anotherSource("page2.pdf");
  await api(contextToken,"POST","reports",{day:"2019-01-08",metrics:[{...count("2.9"),sourceId:oldFile}]});
  await api(contextToken,"POST","reports",{day:"2023-11-26",metrics:[{...count("1.3"),sourceId},
    {...count("4"),name:"同源白细胞",sourceId},{...count("9"),name:"手录指标"},{...count("5"),name:"第二页",sourceId:secondPage}]});
  await api(contextToken,"POST","reports",{day:"2024-01-01",metrics:[{...count("9"),name:"截止日期之后"}]});
  const record = (await get(contextToken)).reports.find(r => r.day === "2023-11-26");
  const scoped = {...selector,code:record.metrics.find(m => m.name === "目标计数").code,throughDay:record.day};
  for (const scope of ["source","report"]) {
    const request = {...scoped,scope,contextDay:record.day};
    if (scope === "report") {
      for (const cached of [false,true]) {
        const stream = await fetch(base + "/api/trend", {method:"POST",
          headers:{Authorization:"Bearer " + contextToken,"Content-Type":"application/json",Accept:"text/event-stream"},
          body:JSON.stringify(request),signal:AbortSignal.timeout(15000)});
        assert.match(stream.headers.get("content-type"),/text\/event-stream/);
        const decoder = new TextDecoder();
        let wire = "";
        for await (const chunk of stream.body) {
          wire += decoder.decode(chunk,{stream:true});
          if (wire.includes('"phase":"output"')) finishTrend();
        }
        assert.equal(wire.includes('"phase":"output"'), !cached);
        assert.equal(wire.includes("private-progress-fixture"), false);
        assert.match(wire,/event: result/);
        assert.ok(wire.includes('"cached":' + cached));
        assert.match(wire,/合成分析/);
      }
    } else assert.equal((await api(contextToken,"POST","trend",request)).cached,false);
    assert.equal((await api(contextToken,"POST","trend",request)).cached,true);
  }
  await api(contextToken,"POST","trend",{...scoped,scope:"source",contextDay:"2018-01-08"},400);
  await api(contextToken,"POST","trend",{...scoped,scope:"report",contextDay:"2024-01-01"},400);
  await api(contextToken,"POST","trend",{...scoped,scope:"report",contextDay:record.day,consent:false},400);
  await api(contextToken,"POST","trend",{...scoped,scope:"all"},400);
  await api(bob,"POST","trend",{...scoped,scope:"report",contextDay:record.day},400);
  const history = () => api(contextToken,"GET","analysis/history");
  const {entries:previousEntries, total:previousTotal} = await history();
  assert.equal(previousEntries.length,2,"cache reads must not duplicate saved results");
  assert.equal(previousTotal,previousEntries.length);
  multiExpected = [["2019-01-08",["目标计数"]],["2023-11-26",["目标计数","同源白细胞","第二页"].sort()]];
  const abandoned = new AbortController();
  const disconnected = await fetch(base + "/api/trend", {method:"POST",
    headers:{Authorization:"Bearer " + contextToken,"Content-Type":"application/json",Accept:"text/event-stream"},
    body:JSON.stringify({...scoped,scope:"source",sourceIds:[oldFile,secondPage,sourceId]}), signal:abandoned.signal});
  const reader = disconnected.body.getReader();
  let progress = "";
  while (!progress.includes('"phase":"output"')) {
    const packet = await reader.read();
    assert.equal(packet.done,false);
    progress += new TextDecoder().decode(packet.value);
  }
  abandoned.abort();
  await reader.cancel().catch(() => {});
  await new Promise(resolve => setTimeout(resolve,1500));
  finishTrend();
  let historyEntries;
  for(let attempt=0; attempt<50; ++attempt) {
    historyEntries = (await history()).entries;
    if (historyEntries.length === 3) break;
    await new Promise(resolve => setTimeout(resolve,100));
  }
  assert.equal(historyEntries.length,3,"closing the stream must still save the result");
  assert.equal(historyEntries[0].contextDay,"2019-01-08、2023-11-26");
  assert.ok(historyEntries[0].createdAt > 0);
  assert.equal(historyEntries[0].title,"目标计数比对");
  assert.ok(!Object.hasOwn(historyEntries[0],"summary"));
  const savedId = historyEntries[0].id;
  assert.equal((await api(contextToken,"GET","analysis/detail?id=" + savedId)).summary,"合成分析");
  for (const stranger of [bob, (await signIn(adminCredentials)).token]) {
    await api(stranger,"GET","analysis/detail?id=" + savedId,undefined,404);
    const strangerHistory = await api(stranger,"GET","analysis/history");
    assert.ok(!strangerHistory.entries.some(entry => entry.id === savedId));
    assert.equal(strangerHistory.total,strangerHistory.entries.length);
  }
  await api("invalid-session","GET","analysis/detail?id=" + savedId,undefined,401);
  await api("","GET","analysis/history",undefined,401);
  const earlier = await api(contextToken,"GET","analysis/history?id=" + savedId);
  assert.deepEqual(earlier.entries,previousEntries);
  assert.equal(earlier.total,historyEntries.length,"the user's total includes records before and after the cursor");
  const emptyPage = await api(contextToken,"GET","analysis/history?id=1");
  assert.deepEqual(emptyPage.entries,[]);
  assert.equal(emptyPage.total,historyEntries.length);
  assert.equal((await api(contextToken,"POST","trend",{...scoped,scope:"source",sourceIds:[sourceId,oldFile,secondPage]})).cached,true);
  await api(contextToken,"POST","trend",{...scoped,scope:"source",sourceIds:[oldFile,99999999]},400);
  multiExpected[1][1].push("手录指标"); multiExpected[1][1].sort();
  await api(contextToken,"POST","trend",{...scoped,scope:"report",days:["2023-11-26","2019-01-08"]});
  multiExpected = null;
  allDisagree=true;
  for(let i=0;i<3;i++){
    await api(alice,'POST','import/draft',{...selector,text:'模拟三次分歧'},422);
  }
  await api(alice,'POST','import/draft',{...selector,text:'超出每日预算'},429);
  assert.equal(calls,12);
  assert.ok((await get(bob)).documentProviders.includes('GPT'));
  const pdf = samplePdf();
  assert.equal((await sendDocument(pdf, 'application/pdf', false)).status,400);
  assert.equal((await sendDocument(pdf, 'image/png')).status,400);
  assert.equal(documentCalls,0);
  const png = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jXKkAAAAASUVORK5CYII=','base64');
  const max = 8 * 1024 * 1024;
  // The seven-digit xref offset adds four characters relative to the tiny PDF.
  const largePdf = samplePdf(max - samplePdf(max).length + max);
  assert.equal(largePdf.length,max);
  nativePdf = largePdf;
  const platformPdf = (token,body) => fetch(base + '/api/import/draft?provider=DeepSeek&consent=true',{
    method:'POST',headers:{Authorization:'Bearer ' + token,'Content-Type':'application/pdf'},body
  });
  assert.equal((await platformPdf(alice,pdf)).status,429);
  const oversizedStatus = await new Promise((resolve,reject) => {
    const req = http.request(base + '/api/import/draft?provider=DeepSeek&consent=true',{
      method:'POST',headers:{Authorization:'Bearer ' + contextToken,'Content-Type':'application/pdf','Content-Length':max+1}
    }, res => { res.resume(); resolve(res.statusCode); });
    req.on('error',reject);
    req.setTimeout(5000,() => req.destroy(new Error('未及时拒绝超限 PDF')));
    req.end();
  });
  assert.equal(oversizedStatus,413);
  assert.deepEqual(nativeCalls,[]);
  const nativeResult = await platformPdf(contextToken,largePdf);
  assert.equal(nativeResult.status,200,await nativeResult.clone().text());
  assert.equal((await nativeResult.json()).attempts,2);
  assert.deepEqual(nativeCalls,['POST /deepseek/files','POST /v1/chat/completions',
    'POST /v1/chat/completions','DELETE /deepseek/files/file-platform-fixture']);
  for (const fixture of [{mime:'application/pdf',data:pdf,retry:true},{mime:'image/png',data:png},{mime:'application/pdf',data:largePdf}]) {
    documentFixture = fixture;
    documentCalls = 0;
    const response = await sendDocument(fixture.data, fixture.mime);
    assert.equal(response.status,200,await response.clone().text());
    const result = await response.json();
    assert.equal(result.attempts,fixture.retry ? 3 : 2);
    assert.equal(result.metrics[0].value,'62');
    assert.equal(documentCalls,result.attempts);
  }
  documentFixture = {mime:'image/png',data:png,disagree:true};
  documentCalls = 0;
  assert.equal((await sendDocument(png,'image/png')).status,422);
  assert.equal(documentCalls,3);
  const reordered = await api(bob,'POST','import/draft',{...selector,text:'合成同名顺序'});
  assert.equal(reordered.attempts,2);
  assert.deepEqual(reordered.metrics.filter(row=>row.name==='同一原名').map(row=>[row.value,row.sourcePage]).sort(),[['1',1],['2',2]]);
  assert.equal(reordered.metrics.find(row=>row.name==='合成 A').sourcePage,0,'分次识别页码不同时不猜来源页');

  const manager = (await signIn(adminCredentials)).token;
  const {standards} = await api(bob,'GET','standards');
  const standard = standards.find(row=>row.code === current.metrics[0].code);
  assert.equal(standard.name,'体重');
  const edit = {code:standard.code,keywords:[fitKeyword]};
  await api('', 'GET','standards',undefined,401);
  await api(bob,'POST','admin/standards',{...edit,admin:true},403);
  const suggestionRequest = {provider:'DeepSeek',consent:true,name:fitKeyword,unit:'kg',sex:'female'};
  await api(bob,'POST','standards/suggest',suggestionRequest,403);
  await api(manager,'POST','standards/suggest',{...suggestionRequest,consent:false},400);
  assert.equal(suggestionCalls,0);
  const suggestion = await api(manager,'POST','standards/suggest',suggestionRequest);
  assert.deepEqual(suggestion,{code:standard.code,group:standard.group,name:standard.name,keyword:fitKeyword,sexScope:'all',isPrivate:false});
  assert.equal(suggestionCalls,1);
  for (const name of ['合成缺少标记','合成错误类型']) {
    await api(manager,'POST','standards/suggest',{...suggestionRequest,name},422);
  }
  const proposed = await api(manager,'POST','standards/suggest',{...suggestionRequest,name:'合成待核私项'});
  assert.equal(proposed.code,'');
  assert.equal(proposed.isPrivate,true);
  const beforeAdoption = await api(bob,'GET','standards');
  assert.ok(!beforeAdoption.standards.find(row=>row.code===standard.code).keywords.includes(fitKeyword));
  await api(bob,'POST','reports',{day:'2023-01-01',metrics:[{...metric('59'),name:fitKeyword}]});
  await api(bob,'POST','reports',report('2024-01-01','61'));
  assert.ok((await get(bob)).reports[1].metrics[0].code.startsWith('raw/'));
  await api(manager,'POST','admin/standards',edit);
  const again = await api(manager,'POST','admin/standards',edit);
  const updated = again.standards.find(row=>row.code===standard.code);
  assert.equal(updated.editableKeywords.filter(name=>name===fitKeyword).length,1);
  const aligned = await get(bob);
  assert.equal(aligned.reports[1].metrics[0].name, fitKeyword);
  assert.equal(aligned.reports[1].metrics[0].code, standard.code);
  assert.equal(aligned.comparison[0].delta,'+2');
  const spelling = '体　重';
  await api(bob,'POST','reports',{day:'2024-02-01',metrics:[{...metric('130'),name:spelling,unit:'lb'}]});
  let latest = await get(bob);
  assert.equal(latest.reports[0].metrics[0].code,standard.code);
  assert.equal(latest.reports[0].metrics[0].name,spelling);
  assert.equal(latest.comparison[0].delta,null);
  const cholesterol = standards.find(row=>row.keywords.some(keyword=>keyword.toUpperCase()==='TC'));
  assert.ok(cholesterol);
  await api(bob,'POST','reports',{day:'2024-03-01',metrics:[
    {...metric('5.1'),name:'ＴＣ',unit:'mmol/L'},
    {...metric('62'),name:fitKeyword},
    metric('63'),
    {...metric('55'),name:'去脂体重'},
  ]});
  latest = await get(bob);
  assert.equal(latest.reports[0].metrics[0].code,cholesterol.code);
  assert.deepEqual(latest.reports[0].metrics.slice(1).map(row=>row.value),['62','63','55']);
  assert.equal(new Set(latest.reports[0].metrics.map(row=>row.code)).size,4);
  assert.ok(latest.reports[0].metrics[3].code.startsWith('raw/'));
  for(const row of latest.reports.slice(0,2)) await api(bob,'DELETE','reports?id='+row.id,{revision:row.revision});
  const customName = '合成小项' + testId;
  const create = {group:'合成分组',name:customName,units:['kg'],keywords:[fitKeyword],policy:'numeric'};
  const added = (await api(manager,'POST','admin/standards',create)).standards.find(row=>row.name===customName);
  assert.ok(added?.code && added.code !== standard.code);
  assert.equal((await api(manager,'POST','admin/standards',create)).standards.filter(row=>row.name===customName).length,1);
  assert.ok((await get(bob)).reports[1].metrics[0].code.startsWith('raw/'),'ambiguous keywords must stay unclassified');
  await api(manager,'POST','admin/standards',{code:added.code,removeKeywords:[fitKeyword]});
  assert.equal((await get(bob)).reports[1].metrics[0].code, standard.code);
  await api(manager,'POST','admin/standards',{code:standard.code,removeKeywords:[fitKeyword]});
  assert.ok((await get(bob)).reports[1].metrics[0].code.startsWith('raw/'));
} finally { relay.close(); relay.closeAllConnections(); }
await verifyReportSources(alice, bob, (await signIn(adminCredentials)).token);
await verifyIntake(alice);
for(const row of (await get(alice)).reports) {
  assert.deepEqual(await api(alice,'DELETE','reports?id='+row.id,{revision:row.revision}), {deleted:true});
}
assert.equal((await get(alice)).reports.length,0);
const secondLogin = await signIn(bobAccount.credentials);
await api(bob, 'POST', 'auth/password', {currentPassword:password(),newPassword:password()}, 403);
const newPassword = password();
assert.deepEqual(await api(bob, 'POST', 'auth/password', {currentPassword:bobAccount.credentials.password,newPassword}), {changed:true});
await api(bob, 'GET', 'archive', undefined, 401);
await api(secondLogin.token, 'GET','archive',undefined,401);
await signIn(bobAccount.credentials, 401);
const bobAfterChange = await signIn({...bobAccount.credentials,password:newPassword});
assert.deepEqual(await api(bobAfterChange.token,'DELETE','auth/token'), {revoked:true});
await api(bobAfterChange.token,'GET','archive',undefined,401);
await aliceAccount.review('rejected');
await api(alice,'GET','archive',undefined,401);
await signIn(aliceAccount.credentials,403);
await aliceAccount.review('approved');
await api(alice,'GET','archive',undefined,401);
const ttlSeconds = Number(process.env.TEST_AUTH_TTL_SECONDS);
if (ttlSeconds) {
  const {token} = await signIn(aliceAccount.credentials);
  await delay(ttlSeconds * 600);
  await get(token);
  await delay(ttlSeconds * 600);
  await get(token);
  await delay(ttlSeconds * 1000 + 250);
  await api(token,'GET','archive',undefined,401);
}
console.log('Accounts, Redis sessions, archive, provenance, sex scopes, isolation and model flows passed');
