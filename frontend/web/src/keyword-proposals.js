// 候选只用于管理员预览。新标准沿用报告的完整名称，保留侧别、方法和测量条件。
const existing = [
  ["空腹血葡萄糖", "mmol/L", "fpg"],
  ["白细胞计数", "10^9/L", "血常规/白细胞"],
  ["红细胞计数", "10^12/L", "血常规/红细胞"],
  ["血小板计数", "10^9/L", "血常规/血小板"],
  ["中中性粒细胞绝对值", "10^9/L", "血常规/中性粒细胞数"],
  ["红细胞比容", "L/L", "血常规/红细胞压积"],
  ["平均血小板体积", "fL", "血常规/血小板平均体积"],
  ["红细胞分布宽度-标准差", "fL", "血常规/红细胞分布宽度-SD"],
];

const proposed = [
  ["心电图", "ms", ["PR间期", "QRS时限", "QT间期", "QTC间期"]],
  ["心电图", "Angle", ["P电轴", "QRS电轴", "T电轴"]],
  ["心电图", "mV", ["RV5", "SV1"]],
  ["心电图", "", ["心电图"], "qualitative"],
  ["一般检查", "%", ["体脂肪率"]],
  ["血常规", "%", ["中间细胞百分比", "红细胞分布宽度-变异系数"]],
  ["血常规", "10^9/L", ["中间细胞绝对值"]],
  ["眼科", "mmHg", ["左眼非接触性眼压", "右眼非接触性眼压"]],
  ["眼科", "", ["矫正视力(左)", "矫正视力(右)"]],
  ["免疫检查", "", ["乙型肝炎病毒e抗体", "乙型肝炎病毒e抗原", "乙型肝炎病毒核心抗体", "乙型肝炎病毒表面抗体", "乙型肝炎病毒表面抗原"], "qualitative"],
  ["胃功能", "pmol/l", ["胃泌素17"]],
  ["幽门螺杆菌检测", "", ["碳14-尿素呼气试验"], "qualitative"],
  ["血液流变学", "", ["全血低切相对指数", "全血高切相对指数", "红细胞刚性指数", "红细胞变形指数TK", "红细胞聚集指数", "血沉方程K值"]],
];

export function suggestKeyword(raw, standards) {
  const {name, unit = "", sex = "unknown"} = raw;
  // 目录已收录但仍未归类可能是同一报告内的歧义，不能再建同名标准。
  if (standards.some(item => item.name === name || item.keywords?.includes(name))) return null;
  const alias = existing.find(([label, allowedUnit]) => label === name && allowedUnit === unit);
  if (alias) {
    const target = standards.find(item => item.code === alias[2]);
    if (!target || !target.units?.includes(unit) || !["all", sex].includes(target.sexScope || "all")) return null;
    return {...target, sexScope: target.sexScope || "all"};
  }
  for (const [group, allowedUnit, names, policy = "numeric"] of proposed) {
    if (unit === allowedUnit && names.includes(name)) {
      return {code:"", group, name, policy, units:[unit], sexScope:"all"};
    }
  }
  return null;
}
