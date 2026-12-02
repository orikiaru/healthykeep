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

并发用例让 3 份虚构 PDF 同时停在模拟提供商的首轮，再提交第 4 份，应收到 HTTP 503、`X-HealthyKeep-Import-Busy: 1` 和 `Retry-After`。同时重提占用中的同一原件应收到 409。放行后，前三份分别生成草稿，第 4 份可用原来源编号重试。已用 10 次时并发提交，检查提供商最终恰好收到 12 次调用，之后再提交返回 429。

个人 ChatGPT 线路另起一个省略平台 GPT 配置的服务实例。用同一个虚构成员依次验证未保存密钥时的可调用列表、通过 HTTPS 加密保存后的 PDF 识别、另一成员的线路隔离，以及撤销后的列表。浏览器用例同时检查两种提供商选项、密码类型的输入框和与各提供商绑定的 AES-GCM 密文。

| 业务场景 | 关键通过条件 |
| --- | --- |
| 账号、角色与会话 | 待审核及被拒账号登录返回 403。普通账号无法审核或修改标准。改密使两个旧令牌均失效，退出撤销当前令牌，空闲超时返回 401。 |
| 同日补录 | 空名称跳过，新项目添加，已有空字段补齐。重复值及数值等价格式保持原版本；同名结果、单位或参考值冲突时返回 409，整批回滚。并发补录保留两边新增的项目；两个并发 PUT 使用相同 revision 时，一个成功、另一个返回 409。 |
| 档案与录入来源 | 跨成员读取被拒绝。原件与 JPEG 缩略图读回的类型和字节正确，同一成员的相同原件去重。删除一处引用保留其他引用，批量移除只影响选定来源。删除整份待确认表单后重新读取不到，其他成员不可删除，已归档报告引用的原件保留。 |
| 识别、复核与额度 | 核对通用转发每轮收到的文档字节，DeepSeek 原生线路每轮收到同一文件 ID。分歧触发第三次复核，仍不一致返回 422。不同平台线路按成员和用途分别计数，识别每次调用原子计数，每成员每线路每日最多 12 次；达到上限返回 429。个人线路遵循提供商限制。精确 8 MiB 的 PDF 可识别，超一字节时直连和代理均返回 413。 |
| 标准库与趋势 | 管理员确认采用后关键词才参与拟合。歧义保留原名，适用性别参与筛选。趋势仅使用本人成员、指定项目和截止日期的数据，重复调用命中缓存。 |

## 识别实时进度回归

运行上面的 `backend/tests/run-linux-flow.py`，其隔离 HTTPS 合成提供商在同一识别 POST 上模拟流式输出和普通 JSON 响应。检查 SSE 在模型完成前报告输出活动、两次识别有分歧时进入第三轮并返回结果，且不泄露模型增量内容；另检查上游 429 事件和连续 100 秒无实际输出时的 504。普通 JSON 客户端仍须获得原有响应。流式每轮最多 5 分钟，旧非流式个人模型接口为 75 秒。本段是回归步骤，不表示本次改动已经通过。

## DeepSeek 文件识别验收

使用合成报告和隔离的模拟提供商。个人线路核对图片内联发送、PDF 富版式上传及一小时到期参数。平台线路启用 `HEALTHYKEEP_DEEPSEEK_FILE_RELAY=1`，通过业务直连和 nginx 入口分别检查以下情况。

- 提交精确 8 MiB 的 PDF。核对上传端收到一次原始文件，各轮聊天请求引用同一文件 ID，成功后框架客户端发送一次无正文 DELETE。检查复核和上游调用失败后的文件清理。
- 提交超限一字节的 PDF，预期 413。用当天已耗尽 12 次平台识别额度的成员提交合法 PDF，预期 429。两种情况都应观察到模型转发端的上传与识别请求数为零。
- 生产入口另用合成 PDF 验证 TLS、上游文件解析和流式输出，单独记录结果。真实提供商按页收取解析费用。

## 共享网页与桌面增强工具

使用 Node.js 22.12+、npm 和独立的 Playwright 安装。以下命令在仓库根目录运行。先构建当前源码，再对同一份生产产物运行浏览器用例。

```sh
npm --prefix frontend/client ci
npm --prefix frontend/web ci
npm --prefix frontend/web run build
npm install --prefix "$HOME/.cache/healthykeep-browser" --no-save playwright@1.62.1
export NODE_PATH="$HOME/.cache/healthykeep-browser/node_modules"
"$NODE_PATH/.bin/playwright" install chromium

node --test frontend/web/tests/mobile-client.browser.mjs frontend/web/tests/mobile-import.browser.mjs frontend/web/tests/mobile-standards.browser.mjs
node --test frontend/web/tests/account-menu.browser.mjs frontend/web/tests/batch-import.browser.mjs frontend/web/tests/batch-standards.browser.mjs
node --test frontend/web/tests/trend-references.test.mjs frontend/web/tests/keyword-proposals.test.mjs
```

Windows PowerShell 使用 `$env:NODE_PATH` 指定 Playwright 的 `node_modules` 目录。使用系统 Edge 时设置 `$env:HK_BROWSER_CHANNEL = 'msedge'`，然后执行上述 Node 测试命令。用例启动本机预览，拦截业务和模型请求。所有报告、账号、密钥及模型回包都使用虚构样本。

- 共享入口从首页按钮进入登录和档案，检查指标曲线、同意后才发送趋势请求、按编号查看完整历史正文、编辑版本，以及转到桌面工具时复用登录。[共享主流程用例](../frontend/web/tests/mobile-client.browser.mjs)
- 通过真实文件选择框上传三份合成 PDF，服务并发上限设为 2，检查实际在途峰值、逐份原件字节、发送副本的两页文字和字号、核对后才写入报告。本轮一份 1,199,584 字节样本压至 63,052 字节。此数值是指定夹具的观测值，各报告的压缩率取决于字体、图片和扫描方式。[共享批量录入用例](../frontend/web/tests/mobile-import.browser.mjs)
- 普通成员按报告性别查看标准，管理员调用 AI 获得预览，采用建议并最终确认才写入。批量用例核对只保存已勾选建议。单独验收某次 H5 编译时，可设置 `HK_STANDARDS_H5_DIR` 为独立的 H5 输出目录。[共享标准库用例](../frontend/web/tests/mobile-standards.browser.mjs)
- 桌面增强入口为 `/desktop.html`。覆盖两种角色的账号菜单与返回、来源和档案记录、批量导入限流、标准拟合的单位和同名冲突、部分成功重试。共享的参考线和关键词纯函数分别有独立用例。[桌面账号与档案](../frontend/web/tests/account-menu.browser.mjs) · [桌面批量录入](../frontend/web/tests/batch-import.browser.mjs) · [桌面批量标准](../frontend/web/tests/batch-standards.browser.mjs) · [参考线](../frontend/web/tests/trend-references.test.mjs) · [关键词](../frontend/web/tests/keyword-proposals.test.mjs)

## 微信与 App 构建

```sh
npm --prefix frontend/client run build:mp-weixin
node --test frontend/wechat/tests/entry.test.cjs
npm --prefix frontend/client run build:app
```

微信开发者工具导入 `frontend/wechat` 工程，`miniprogramRoot` 指向 `miniapp/generated/`。该目录由共享源码编译生成。用腾讯 WCC 和 WCSC 编译产物中的 WXML 与 WXSS，核对页面和组件路径可解析。入口测试同时核对页面路由、模拟器回环地址限制和合成密钥信封。本轮已完成微信 WCC/WCSC 编译。设备请求域名通过 `VITE_API_BASE_URL` 配置为有效 HTTPS 地址，并在微信后台登记合法域名。

App 编译产物在 `frontend/client/dist/build/app`。Android、iOS 签名安装和微信真机交互仍待验证。使用虚构文件在设备上核对微信聊天文件选择、系统文档选择器、相机/相册、来源 PDF/图片预览、凭据保存及网络权限。App 当前只记账号，会话令牌只存进程内存。审核期间公网入口保持关闭。

### 本轮结果

Web 生产构建的共享页面、桌面增强页面与纯函数回归合计 **39/39**，微信接口和入口回归 **3/3**。腾讯 WCC/WCSC 完成 9 个已注册页面及其组件的模板与样式编译。WSL 本机 HTTPS 已核对 `/`、`/mobile/`、`/desktop.html` 及其脚本和样式，匿名访问 `/api/archive` 返回 HTTP 401。App 资源已生成，签名安装、微信和 Android、iOS 真机验收仍待进行。

## 部署后只读检查

历史记录的接口回归在隔离成员下准备 23 条带正文的分析和一条只剩标题的旧记录。首页应返回 20 条、总数 23，按末条 ID 继续读取后返回其余 3 条。两页都只计入当前成员能打开的记录。生产验证只请求页面资源和匿名鉴权接口。

将 `HEALTHYKEEP_URL` 设为本次发布的 Web 根地址，保留发布时的 `frontend/web/dist`。从可以直连该入口的机器运行。

```sh
node frontend/web/tests/deployment-smoke.mjs "${HEALTHYKEEP_URL:?请设置本次发布的 Web 根地址}"
```

[部署冒烟脚本](../frontend/web/tests/deployment-smoke.mjs) 获取 `/`、`/mobile/` 和 `/desktop.html`，比较前两个入口是否为同一份页面，逐字节核对两个入口构建实际引用的 JS 和 CSS，再匿名读取档案。资源一致、档案返回 401 且带 UTF-8 文本说明时通过。整个过程只发 GET 请求。

在 WSL 的本地 HTTPS 入口，再用虚构账号做一次浏览器验收。进入历史目录时，网络面板的 `/api/analysis/detail` 请求数应为 0。点击第 2 条后应为 1，返回后目录保留原位置。到个人模型密钥页选择 ChatGPT，检查密钥状态接口返回 200 和输入框类型为 `password`。选择两份虚构 PDF，检查两个文件名和服务报告的并发上限；到这一步即可验证部署，无须调用外部收费模型。

## 按改动追加的验收

| 改动 | 操作和观察 |
| --- | --- |
| 文档压缩、OCR、识别页 | 用完全虚构的照片、文字 PDF 和扫描 PDF 核对预览文字、PDF 页数及文字层。分别选择单份和多份 PDF，确认保存的原件与输入逐字节一致。检查送给模型的 PDF 仍可阅读，图片压缩以约 100 KB 为目标。文字模式核对 OCR 或粘贴的文字并同意后发送。单独上传高清影像时比对原始字节。取消后迟到结果不能回填表单。 |
| 来源预览与删除 | 给两项指标绑定同一来源，给第三项绑定另一来源。展开缩略图对照原件，依次验证单项移除、按来源批量移除和取消。保存后重新打开报告核对保留项。用旧的无缩略图 PDF 来源打开待核对表单，检查首屏生成 JPEG 预览。多页报告点击指标时应打开其来源页。浏览器后退应关闭原件，保留批量列表或核对编辑器。 |
| 真实模型线路 | 在已配置且获授权的线路上逐条用合成报告验证文档支持、独立识别与趋势建议。记录模型、输入类型、状态和实际调用次数。 |
| 报告原件查看 | Edge 回归验证按指标关联查看本次和上次原件、两页 PDF 翻页以及按原名下载的字节与原件一致。 |
| PDF 后台与归属 | 业务回归覆盖上传后返回、后台完成、重新登录读取、跨成员拒绝和保存；核对失败不产生正式报告。服务重启期间任务不自动恢复。 |
| 批量 PDF 与整份删除 | 选择多份 PDF，核对并发上限、队列自动补位、各份进度、原始字节、缩略图、识别文件和指标页码；跨账号及标签检查服务最多同时接收 3 份识别任务，等待容量不扣模型额度。批次内进入核对页时队列可继续补位；返回档案退出批次后不再启动新文件；打开来源后返回对应批次或表单。失败单独重试，成功表单可重新打开。删除整份待确认表单后复查归属与已归档来源保留。单份 PDF 草稿检查数值与范围书写等价时去重、保留首条原文及首个有效页码；不同值、范围、比较符或单位保留冲突。核对旧草稿和不同来源的既有归档行为。 |
| 档案记录入口 | 档案分别显示历史分析和待确认表单数量，只读取数量和首批目录。单击「查看历史记录」后，核对全量清单的编号、日期和标题及排序；选择一条才读取该条完整正文，返回清单后保留原位置。使其中一条正文读取失败，重试后应只增加该条请求。清单返回档案，浏览器后退按层级返回。待确认表单由另一按钮单独进入。 |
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
