# HealthyKeep 业务回归

从仓库根目录执行以下命令。提交业务改动前运行 Linux 接口回归和 Web 回归。部署后用同一次构建的 `dist` 核对线上入口。各步骤以进程退出码为准，有断言失败时先保留失败的用例名和输出。所有 OCR、模型和真机验收只使用完全虚构的样本；真实提供商、生产 HTTPS 和真机仍待验收。

## Linux 单线程服务

准备普通 Linux 用户、Git、CMake、C++20 编译器和 Python 3.8+；密钥轮换回归需要 Python 的 `PyMySQL` 和 `cryptography`。将 MySQL 8 的 `mysqld` 和 `mysql`、支持 `GETEX` 的 Redis 6.2+ 的 `redis-server`、nginx、Node.js 22.12+、`qpdf` 和 `prlimit` 放到 `PATH` 中。Linux x86-64 的框架依赖见 [openidea SDK 说明](../vendor/openidea/cbaselib/3rd/prebuilt/linux-x64/README.md)。

```sh
git submodule update --init --recursive
cmake -S . -B build/service -DCMAKE_BUILD_TYPE=Release
cmake --build build/service --target healthykeep --parallel 2
HK_TEST_ROTATE=1 python3 backend/tests/run-linux-flow.py
```

[Linux 回归入口](../backend/tests/run-linux-flow.py) 在私有临时目录启动 MySQL、Redis、业务服务和 nginx，使用回环地址及临时端口。它从项目 SQL 初始化空库，经注册接口创建随机管理员，再在该库中授予审核权限。退出时清理本次启动的进程、数据库和临时凭据。若在另一份同版本源码中编译，可将 `HK_TEST_BINARY` 指向对应的 Linux 可执行文件。

脚本通过业务服务直连和项目 nginx 配置分别执行 [HTTP 业务用例](../backend/tests/mysql-flow.mjs)。模型转发在本机模拟，输入使用合成报告。第二轮还使用 20 秒的会话有效期，验证两次操作续期和空闲超时。看到以下末行且退出码为零即通过。

```text
PASS: direct HTTP, nginx, Redis expiry and upload limits. Test services stopped.
```

| 业务场景 | 关键通过条件 |
| --- | --- |
| 账号、角色与会话 | 待审核及被拒账号登录返回 403。普通账号无法审核或修改标准。改密使两个旧令牌均失效，退出撤销当前令牌，空闲超时返回 401。 |
| 同日补录 | 空名称跳过，新项目添加，已有空字段补齐。重复值及数值等价格式保持原版本；同名结果、单位或参考值冲突时返回 409，整批回滚。并发补录保留两边新增的项目；两个并发 PUT 使用相同 revision 时，一个成功、另一个返回 409。 |
| 档案与录入来源 | 跨成员读取被拒绝。原件与 JPEG 缩略图读回的类型和字节正确，同一成员的相同原件去重。删除一处引用保留其他引用，批量移除只影响选定来源。删除整份待确认表单后重新读取不到，其他成员不可删除，已归档报告引用的原件保留。 |
| 识别、复核与额度 | 核对通用转发每轮收到的文档字节，DeepSeek 原生线路每轮收到同一文件 ID。分歧触发第三次复核，仍不一致返回 422。不同线路按成员和用途分别计数，达到该线路每日调用上限返回 429。精确 8 MiB 的 PDF 可识别，超一字节时直连和代理均返回 413。 |
| 标准库与趋势 | 管理员确认采用后关键词才参与拟合。歧义保留原名，适用性别参与筛选。趋势仅使用本人成员、指定项目和截止日期的数据，重复调用命中缓存。 |

## 识别实时进度回归

运行上面的 `backend/tests/run-linux-flow.py`，其隔离 HTTPS 合成提供商在同一识别 POST 上模拟流式输出和普通 JSON 响应。检查 SSE 在模型完成前报告输出活动、两次识别有分歧时进入第三轮并返回结果，且不泄露模型增量内容；另检查上游 429 事件和连续 100 秒无实际输出时的 504。普通 JSON 客户端仍须获得原有响应。流式每轮最多 5 分钟，旧非流式个人模型接口为 75 秒。本段是回归步骤，不表示本次改动已经通过。

## DeepSeek 文件识别验收

使用合成报告和隔离的模拟提供商。个人线路核对图片内联发送、PDF 富版式上传及一小时到期参数。平台线路启用 `HEALTHYKEEP_DEEPSEEK_FILE_RELAY=1`，通过业务直连和 nginx 入口分别检查以下情况。

- 提交精确 8 MiB 的 PDF。核对上传端收到一次原始文件，各轮聊天请求引用同一文件 ID，成功后框架客户端发送一次无正文 DELETE。检查复核和上游调用失败后的文件清理。
- 提交超限一字节的 PDF，预期 413。用当天已耗尽 12 次平台识别额度的成员提交合法 PDF，预期 429。两种情况都应观察到模型转发端的上传与识别请求数为零。
- 生产入口另用合成 PDF 验证 TLS、上游文件解析和流式输出，单独记录结果。真实提供商按页收取解析费用。

## Web 生产构建与浏览器

使用 Node.js 22.12+ 和 npm。浏览器回归另需 Playwright。以下命令把浏览器测试依赖装入独立目录。

```sh
npm --prefix frontend/web ci
npm --prefix frontend/web run build
npm install --prefix "$HOME/.cache/healthykeep-browser" --no-save playwright@1.62.1
export NODE_PATH="$HOME/.cache/healthykeep-browser/node_modules"
"$NODE_PATH/.bin/playwright" install chromium
node --test frontend/web/tests/trend-references.test.mjs frontend/web/tests/keyword-proposals.test.mjs frontend/web/tests/account-menu.browser.mjs frontend/web/tests/batch-import.browser.mjs frontend/web/tests/batch-standards.browser.mjs
```

在已安装 Edge 的工作站上可设置 `HK_BROWSER_CHANNEL=msedge`，跳过 Chromium 下载。Windows PowerShell 使用 `$env:NODE_PATH` 指定包含 `playwright` 的 `node_modules` 目录，使用 `$env:HK_BROWSER_CHANNEL = 'msedge'` 选择 Edge，最后一条 Node 命令相同。

- [账号菜单浏览器用例](../frontend/web/tests/account-menu.browser.mjs) 自动启动本地生产构建预览，模拟两种身份的 API 响应。普通用户和管理员各跑 320px、1440px 两种视口。验证两个页签共用一个菜单、审核入口按角色显示、Esc 恢复焦点、点外部收起、退出撤销请求，以及窄屏长账号无横向滚动。
- 从档案进入修改密码后返回档案。从指标标准库输入搜索词后进入修改密码或审核，点取消、返回按钮或浏览器后退，回到标准库并保留搜索词。
- [参考线用例](../frontend/web/tests/trend-references.test.mjs) 检查不同报告的参考上下限、就近补线、来源及报告原文。缺单边界、定性文字、不同单位和不同性别分别有断言。该用例的通过数量以本次运行输出为准。

## 部署后只读检查

历史记录的接口回归在隔离成员下准备 23 条带正文的分析和一条只剩标题的旧记录。首页应返回 20 条、总数 23，按末条 ID 继续读取后返回其余 3 条。两页都只计入当前成员能打开的记录。生产验证只请求页面资源和匿名鉴权接口。

将 `HEALTHYKEEP_URL` 设为本次发布的 Web 根地址，保留发布时的 `frontend/web/dist`。从可以直连该入口的机器运行。

```sh
node frontend/web/tests/deployment-smoke.mjs "${HEALTHYKEEP_URL:?请设置本次发布的 Web 根地址}"
```

[部署冒烟脚本](../frontend/web/tests/deployment-smoke.mjs) 获取首页和它实际引用的 JS、CSS，逐字节与本地构建比较，再匿名读取档案。资源一致、档案返回 401 且带 UTF-8 文本说明时通过。整个过程只发 GET 请求。

## 按改动追加的验收

| 改动 | 操作和观察 |
| --- | --- |
| 文档压缩、OCR、识别页 | 用完全虚构的照片、文字 PDF 和扫描 PDF 核对预览文字、PDF 页数及文字层。分别选择单份和多份 PDF，确认保存的原件与输入逐字节一致。检查送给模型的 PDF 仍可阅读，图片压缩以约 100 KB 为目标。文字模式核对 OCR 或粘贴的文字并同意后发送。单独上传高清影像时比对原始字节。取消后迟到结果不能回填表单。 |
| 来源预览与删除 | 给两项指标绑定同一来源，给第三项绑定另一来源。展开缩略图对照原件，依次验证单项移除、按来源批量移除和取消。保存后重新打开报告核对保留项。用旧的无缩略图 PDF 来源打开待核对表单，检查首屏生成 JPEG 预览。多页报告点击指标时应打开其来源页。浏览器后退应关闭原件，保留批量列表或核对编辑器。 |
| 真实模型线路 | 在已配置且获授权的线路上逐条用合成报告验证文档支持、独立识别与趋势建议。记录模型、输入类型、状态和实际调用次数。 |
| 报告原件查看 | Edge 回归验证按指标关联查看本次和上次原件、两页 PDF 翻页以及按原名下载的字节与原件一致。 |
| PDF 后台与归属 | 业务回归覆盖上传后返回、后台完成、重新登录读取、跨成员拒绝和保存；核对失败不产生正式报告。服务重启期间任务不自动恢复。 |
| 批量 PDF 与整份删除 | 选择多份 PDF，核对每份依次处理、进度、原始字节、缩略图、识别文件和指标页码；打开来源后返回对应批次或表单。失败单独重试，成功表单可重新打开。删除整份待确认表单后复查归属与已归档来源保留。单份 PDF 草稿检查数值与范围书写等价时去重、保留首条原文及首个有效页码；不同值、范围、比较符或单位保留冲突。核对旧草稿和不同来源的既有归档行为。 |
| 档案记录入口 | 档案分别显示历史分析和待确认表单数量，只读取数量和首批目录。单击「查看历史记录」后，在同一子页核对 23 条记录自动加载、按时间排序以及九段分析全文。使其中一条正文读取失败，重试后应只增加该条请求。页面返回和浏览器后退均应回到档案。待确认表单由另一按钮单独进入。 |
| 标准库批量归类 | 管理员查看本地建议及歧义，选择全部可采用建议后逐项核对；模型推荐仅在选择线路并明确同意后逐项请求，展示次数和错误。检查同名不同单位、关键词冲突、逐项保存与失败重试；普通成员无法操作。 |
| 分页溯源 | 用两页 PDF 检查分页权限、越界、按页重试、缓存和原件下载。核对同名指标在各页的来源；两次识别给出的页码不一致时应为未知。打开缺失页码的旧记录，应提示「该指标未记录来源页码」，并允许从第一页翻阅。 |
| 趋势分析范围 | Edge 回归验证三档预览及切换范围和日期重置同意；Linux 回归验证三档趋势的后端范围校验。预览及模型输入只含日期、项目名、原值、单位和参考范围，无文件或 ID。 |
| 移动客户端 | 浏览器的窄屏回归覆盖 Web 布局。涉及相机、文件选择、原生存储或网络桥接时，另在相应 Android、iOS 或微信真机验证并记录机型与系统版本。 |

中文合成多列表格的照片、文字 PDF 和扫描 PDF 已做 OCR 测试；其中 `10^9/L` 被误读为 `1079/L`，识别结果必须由用户核对，不能推断真实复杂报告的准确率。

提交或发布记录写明 Git 提交号、Linux 构建类型、运行的测试入口和结果。真实模型调用与真机验证单列记录，便于区分已验证的环境。

## BYOK 验收状态

前端构建及浏览器回归结果以本次运行记录为准。Linux 四核机 Release 单线程完整回归在 `HK_TEST_ROTATE=1` 下通过：覆盖轮换后实际调用、平台额度耗尽后个人调用、上游 401、429、503、超时 504、连接失败 502、撤销后平台 429，以及 TLS 和成员隔离。合成线路还核对不同 ID 的地址、模型、个人密钥与平台额度隔离，拒绝与已有 ID 大小写等价的配置；GPT 平台及个人文件请求核对 PDF 文件名、MIME、字节和 PNG 字节。真实提供商线路和生产 HTTPS 尚未验证。隔离环境使用合成凭据检查成员和线路隔离、保存及撤销、HTTP 入口拒绝、可信 HTTPS 入口、个人线路失败不回退、上游错误与脱敏；核对日志和响应不含秘密。客户端与提供商两段均须 TLS，HTTP 代理必须清空 `X-HealthyKeep-Tls`，HTTPS 代理必须覆盖客户端同名头。不得将真实密钥、代理令牌、根密钥或个人数据写入仓库、日志或测试记录。本次 `HK_TEST_ROTATE=1` 回归验证新旧版本解密、重加密及轮换后调用。

轮换回归在安装 Python `PyMySQL` 和 `cryptography` 后运行 `HK_TEST_ROTATE=1 python3 backend/tests/run-linux-flow.py`；脚本为隔离实例生成临时版本根密钥。生产轮换的数据库和密钥环境变量及操作顺序见 [README](../README.md)。

用户 nginx 的 `.mjs` gzip 可通过请求压缩编码，比较传输字节数，并将响应解压后与部署文件逐字节比较；先验证配置再重载。此项独立于业务部署与接口回归。
