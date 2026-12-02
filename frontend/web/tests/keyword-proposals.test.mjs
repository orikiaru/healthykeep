import assert from "node:assert/strict";
import { test } from "node:test";
import { suggestKeyword } from "../src/keyword-proposals.js";

test("已知血常规别名只推荐现有、单位相符的标准", () => {
  const standard = {code:"血常规/红细胞压积", name:"红细胞压积", units:["L/L"], sexScope:"all"};
  const raw = {name:"红细胞比容", unit:"L/L"};
  assert.equal(suggestKeyword(raw, [standard]).code, standard.code);
  assert.equal(suggestKeyword(raw, []), null);
  assert.equal(suggestKeyword({...raw, unit:"%"}, [standard]), null);
  assert.equal(suggestKeyword(raw, [{...standard, keywords:[raw.name]}]), null);
  assert.equal(suggestKeyword(raw, [{...standard, sexScope:"male"}]), null);
});

test("新建候选保留检查方法与侧别，缺乏上下文时留给管理员", () => {
  const raw = {name:"左眼非接触性眼压", unit:"mmHg"};
  assert.deepEqual(suggestKeyword(raw, []), {code:"", name:raw.name, group:"眼科", units:["mmHg"], policy:"numeric", sexScope:"all"});
  assert.equal(suggestKeyword({name:"胆红素", unit:""}, []), null);
  assert.equal(suggestKeyword({name:"平均红细胞血红蛋白浓度", unit:"pg"}, []), null);
  assert.equal(suggestKeyword({name:"乙型肝炎病毒表面抗原", unit:""}, []).policy, "qualitative");
  assert.equal(suggestKeyword({name:"乙型肝炎病毒表面抗原", unit:"IU/ml"}, []), null);
});
