# HealthyKeep · 家庭体检档案

HealthyKeep 提供家庭成员的体检档案。网页默认入口、微信小程序和 App 使用同一个 Vue 3 uni-app 客户端，业务后端使用 C++、openidea 和 MySQL 8。服务只在 Linux 部署和回归。运行接口回归、浏览器测试和发布后只读检查，请参阅[业务回归手册](docs/testing.md)。既往验证记录见[交接记录](todo.md)。

## Ubuntu Server 24.04 从零部署

1. 按[后端安装手册](docs/ubuntu-24.04-backend.md)编译单线程服务，初始化 MySQL、Redis 和首位管理员，在本机确认匿名档案返回 401。
2. 按[前端编译部署手册](docs/ubuntu-24.04-frontend.md)构建共享 H5 和桌面工具，先做回环 HTTPS 冒烟，再按上线计划切换 nginx。微信和 App 的编译、发布边界与回滚步骤也在该手册中。

## 构建与数据库初始化

在 Linux 仓库根目录执行以下命令。准备 CMake 3.20+、C++20 编译器、Python、MySQL 8、Redis 及 openidea 构建所需依赖。常规 PDF 由前端拆页。完整部署还需安装 PDF 录入兜底工具 `qpdf` 和 `/usr/bin/prlimit`，用途见[后端安装手册](docs/ubuntu-24.04-backend.md)。

```sh
cmake -S . -B build/service -DCMAKE_BUILD_TYPE=Release
cmake --build build/service --target healthykeep
```

档案服务固定使用单线程调度业务协程。长时间等待模型响应时协程会让出执行权，同步 MySQL 调用由框架的阻塞池执行。

根目录 CMake 是构建入口，`backend/CMakeLists.txt` 是兼容旧入口的 shim。可执行文件为 `backend/deploy/bin/healthykeep`。配置阶段从 `vendor/openidea` 复制框架到 `backend/.framework`，并从协议源生成模块和 SQL。先在 MySQL 8 中创建空库和可访问该库的业务账号，再将 `backend/module/mysql_script` 中由 `db.proto` 与 `report.proto` 导出的应用表 SQL 逐个导入该库。账号与审核状态保存在 MySQL，令牌保存在 Redis。例如，使用已配置身份的 MySQL 客户端：

```sh
(
  set -e
  mysql -e "CREATE DATABASE IF NOT EXISTS healthykeep CHARACTER SET utf8mb4"
  for sql in backend/module/mysql_script/*.sql; do
    mysql --database=healthykeep < "$sql"
  done
)
```

以上循环仅用于空库初始化。已有部署先备份并核对结构，按部署版本差异增量导入生成的 `provider_keys.sql`、`report_metrics.sql`、`source_pages.sql`、`analysis_history.sql`、`pending_imports.sql`、`model_route_usage.sql` 和 `gateway_keys.sql`，不要重复执行全量初始化；检查命令退出状态和错误。再执行 `backend/tools/backfill-analysis-history.sql` 回填已有分析历史，检查退出状态；先确认生成目录包含所有所需 SQL。本项目不兼容或迁移原 SQLite 数据。

将上一版业务库升级到摘要和趋势版本管理时，先备份并选定当前使用的库。使用已配置身份的 MySQL 客户端，从仓库根目录增量导入本次新增的表。

```sh
mysql --database="${HEALTHYKEEP_MYSQL_DATABASE:-healthykeep}" < backend/module/mysql_script/analysis_heads.sql
mysql --database="${HEALTHYKEEP_MYSQL_DATABASE:-healthykeep}" < backend/module/mysql_script/analysis_inputs.sql
```

导入成功后切换业务程序。旧分析正文和历史编号继续保留，重新生成成功后，新表指向该组输入的最新版本。删除报告时，同时清理依赖该报告的分析历史和缓存；旧摘要没有依赖记录时按比较日期匹配，旧趋势没有依赖记录时按截止日保守清理，因此可能同时删除未实际使用该报告的旧趋势。

设置业务进程环境变量：`HEALTHYKEEP_MYSQL_HOST`（默认 `127.0.0.1`）、`HEALTHYKEEP_MYSQL_PORT`（默认 `3306`）、`HEALTHYKEEP_MYSQL_DATABASE`（默认 `healthykeep`）、必填的 `HEALTHYKEEP_MYSQL_USER`、`HEALTHYKEEP_MYSQL_PASSWORD` 和可选的 `HEALTHYKEEP_MYSQL_CA`（CA 文件路径）。通过安全的环境注入方式提供密码。进程读入口令后从自身环境删除 `HEALTHYKEEP_MYSQL_PASSWORD`；口令只留在数据库驱动中供重连，不写入业务表。升级前先备份，并导入 `backend/module/mysql_script/process_secrets.sql`。Redis 地址、端口和超时在 `backend/deploy/config/healthykeep.toml` 的 `[RedisClient]` 中配置。如实例启用认证，在 `process_secrets` 尚无 `redis-auth` 记录时，从 `HEALTHYKEEP_REDIS_PASSWORD` 导入一次并随即从进程环境删除；已有记录以库为准，环境变量不再覆盖。部署时应使用专用 Redis 并限制网络访问。

## 账号与管理员

成员使用账号和密码注册，待管理员审核通过后才能登录；待审核和被拒绝的账号不能登录。管理员可批准为 `service_only`（档案服务与个人模型密钥）或 `approved`（默认，额外提供公共模型额度），也可调整档位或停用账号。审核不授予管理员身份。登录后令牌保存在 Redis，每次访问通过 GETEX 滑动续期（默认 30 分钟），并核对 MySQL 中的账号、随机盐和会话版本；空库重建后需重新登录。退出时撤销当前令牌，修改密码后所有会话失效，须重新登录。部署初始化时，先通过注册 API 创建账号，再由部署管理员通过私有数据库连接按该用户名条件设置 `accounts` 的 `is_admin`；如需使用公共模型额度，另行批准该账号为 `approved`。操作前先核对该用户名仅对应目标账号，执行后确认恰好一行受影响；不要提交真实账号名或连接凭据。管理员在账号菜单的「账号审核」页面选择档位、拒绝或停用账号。可用档位之间切换保留会话，权限实时生效；停用后旧会话失效，重新批准须重新登录。浏览器登录默认只记账号，也可选择不保存或记住账号和密码。选择记住密码时，浏览器使用不可导出的 Web Crypto 密钥加密并存入 IndexedDB；令牌与账密偏好独立。HTTPS 下令牌同样加密保存，使用本机 HTTP 开发入口时，令牌存放在同源 IndexedDB，每次操作仍由 Redis 校验。HTTP 下记住密码会降级为只记账号。浏览器禁用存储时，登录状态仅在当前页面有效；改密后清除已保存的旧密码。

## 本地运行

在仓库根目录启动后端，默认监听 `127.0.0.1:8766`：

```sh
./backend/deploy/bin/healthykeep --config backend/deploy/config/healthykeep.toml
```

先构建 Vue 页面，再启动独立 Web 静态资源和同源转发服务：

```sh
npm --prefix frontend/client ci
npm --prefix frontend/web ci
npm --prefix frontend/web run build
node frontend/web/dev-server.mjs
```

浏览器打开 http://127.0.0.1:8765。该开发服务默认监听本机 8765，把 `/api/` 转发到本机 8766；可分别通过 `HEALTHYKEEP_WEB_PORT` 和 `HEALTHYKEEP_API_PORT` 调整。生产环境应部署 `frontend/web/dist` 静态资源（参见 `frontend/web/nginx.conf.example`），由 Web 入口把 `/api/` 转发至业务服务。`/` 和 `/mobile/` 打开同一个跨端页面，`/desktop.html` 打开桌面增强工具。首次构建会从游客模板创建本机项目配置。微信开发者工具导入 `frontend/wechat`，已有的 AppID 和调试设置会保留。正式设备访问通过构建时的 `VITE_API_BASE_URL` 指向有效的 HTTPS 服务，微信后台还需配置 request 合法域名。

## 模型转发

档案页右上角显示账号和角色。成员可在账号菜单管理自己的个人模型密钥。管理员在同一页面还可切换到「公共模型密钥」，按线路设置、更换或撤销平台凭据。账号审核另有管理员入口。

已获批成员可浏览按大分组组织的小项目。管理员可创建标准、追加或撤回自定义关键词。已存报告再次打开时会按当前规则匹配，明细保留医院的原始项目名、数值、单位和参考范围。

每份体检报告各自记录体检人性别（男、女或未知）。指标标准的 `sexScope` 可设为通用、男性或女性，默认通用；管理员维护适用范围。查看和匹配报告时按该份报告的性别筛选标准，未知性别使用通用标准；没有匹配标准的原始项目仍保留。未提供性别时按未知处理。

标准可标为隐私标签，旧标准默认公开。AI 推荐同时给出隐私建议，管理员核对后可设为隐私或公开并确认保存；已有标准的建议沿用该标准的审核结果。标准库与报告默认折叠隐私项目，用户主动展开后才显示名称和关键词；切换页面或账号后需重新展开。

管理员可以手工输入关键词和可选单位，也可以从本人的未匹配项目开始。点击「AI 推荐标签」后，服务会把关键词、单位及标准目录发给所选模型。推荐结果供管理员核对，保存后才成为全局匹配规则。关键词冲突时项目保留原名待核对。管理员也可在标准库选择「批量归类」，查看当前档案的未匹配项目，本地严格匹配项可使用「选择全部可采用建议」，逐项核对目标、单位和适用性别后确认保存。存在同名不同单位或同报告归类歧义时需人工核对；保存逐项执行，失败项可修改重试。对尚无建议的项目选择模型并明确同意后，才会逐项发送检查名称、单位、体检人性别和适用标准目录请求 AI 推荐；每项可能消耗一次额度。推荐需勾选确认后才保存，并影响所有成员共用的标准库。

管理员可在账号菜单的模型线路管理中新增、修改和停用线路，分别配置平台及个人 HTTPS 端点、模型、图片和 PDF 支持。线路使用稳定 ID；普通成员只能选择已启用的线路并管理个人密钥。线路配置不保存凭据。已有数据库升级须备份后按版本增量导入生成的 `model_routes.sql` 和 `metric_standards.sql`，再统一切换业务进程。

平台凭据由管理员本人通过可信 HTTPS 入口配置，接口为 `/api/admin/model-key?provider=...`，支持 GET、POST、PUT、DELETE。平台凭据单独加密保存在 `gateway_keys`，与成员的 `provider_keys` 独立；已有个人记录不会迁移为公共凭据。服务仅在进程内解密并向可信 HTTPS 上游注入授权，校验证书；不要将供应商密钥写入 nginx 配置、环境变量、命令行或日志，也不要使用旧 LiteLLM 转发示例。

内置线路默认使用提供商官方 HTTPS 端点；可通过 `HEALTHYKEEP_PLATFORM_DEEPSEEK_URL`、`HEALTHYKEEP_PLATFORM_GPT_URL` 和 `HEALTHYKEEP_PLATFORM_DEEPSEEK_FILES_URL` 配置可信 HTTPS 上游。管理员配置凭据时须确认线路及上游。`HEALTHYKEEP_GPT_DOCUMENTS=1` 或 `HEALTHYKEEP_DEEPSEEK_DOCUMENTS=1` 仅在上游支持兼容的内联文件格式时启用。

可通过 `HEALTHYKEEP_MODEL_ROUTES` 指向 JSON 文件，添加多个 Chat Completions 兼容线路。将以下无密钥模板保存到仓库外仅当前用户可读的私有配置文件，例如 `"$HOME/.config/healthykeep/model-routes.json"`；创建目录并限制权限后再填写实际配置，不要提交该文件。示例使用占位的 HTTPS 平台转发地址；部署前替换为管理员确认可信、实际可访问且证书有效的 HTTPS 上游地址。个人地址须为所选兼容提供商的 HTTPS 聊天端点，模型名须由该端点支持。业务进程和代理应信任上游证书；测试或私有 CA 可使用 `HEALTHYKEEP_PERSONAL_CA` 指向 CA 文件。

```json
{
  "routes": [
    {
      "id": "ClinicA",
      "platformUrl": "https://api.example.com/clinic-a/v1/chat/completions",
      "platformModel": "clinic-a-model",
      "personalUrl": "https://api.openai.com/v1/chat/completions",
      "personalModel": "gpt-4.1-mini",
      "documents": true
    },
    {
      "id": "ClinicB",
      "platformUrl": "https://api.example.com/clinic-b/v1/chat/completions",
      "platformModel": "clinic-b-model",
      "personalUrl": "https://api.example.com/v1/chat/completions",
      "personalModel": "compatible-model",
      "documents": false
    }
  ]
}
```

```sh
mkdir -p "$HOME/.config/healthykeep"
chmod 700 "$HOME/.config/healthykeep"
# 保存并编辑上面的模板后执行
chmod 600 "$HOME/.config/healthykeep/model-routes.json"
export HEALTHYKEEP_MODEL_ROUTES="$HOME/.config/healthykeep/model-routes.json"
```

`id` 为 1–32 个 ASCII 字母、数字、连字符或下划线，作为界面显示名、密钥和用量的稳定标识；ID 忽略大小写后不得重复，也不得与内置 `DeepSeek`、`GPT` 重名，冲突会使启动失败。不要在 URL 或配置文件中写入密钥。`documents` 表示该线路的平台和个人端点都接受兼容的内联 PDF 和图片；仅在两者都支持时启用。配置在启动时读取，修改后重启。更换线路的地址或模型时保留 ID 会继续使用该 ID 下已存的个人密钥和当天额度；需新隔离时使用新 ID。内置线路仍沿用原有环境变量和默认行为。

DeepSeek 原生文件识别通过可信 HTTPS 上游上传、复用并删除提供商文件，服务在进程内添加对应线路的授权头。代理配置只能包含无凭据的地址等路由信息。

Linux 业务进程和密钥轮换工具会禁用 core dump。使用真实凭据时，为它们配置独立的无 swap 服务环境，例如在使用 cgroup v2 的 systemd 单元设置 `MemorySwapMax=0` 并验证生效。有 swap 且无法按服务禁用时，设置 `HEALTHYKEEP_LOCK_MEMORY=1` 并为该服务提供足以覆盖峰值的 memlock 限额。此模式在锁定内存失败时停止启动。轮换工具使用相同保护。

每位成员的每条平台线路每天最多有 12 次识别模型调用，每次调用原子计数。服务先校验单份原件最多 8 MiB，在上传 PDF 到模型提供商前预留首轮额度。已用完额度返回 429。识别通常用两次调用，有分歧时再用一次。上传端点还需为 multipart 请求头和表单字段留出空间。

升级到线路额度版本时，先备份并增量导入 `model_route_usage.sql`，再统一切换所有业务写入进程；新旧版本不要同时处理模型请求。每条线路当天首次计数时继承该成员旧版同用途当日共享用量，避免升级重置额度；后续按线路分别计数，北京时间次日开始独立计算。保留旧 `usage` 和 `recognition_usage` 表供升级当天继承。

识别文本、摘要和趋势发送模型前会按身份标签过滤整行，例如姓名、单位、证件号码及联系方式；这只是按标签匹配，并不能保证去除所有身份信息，同行的其他内容也会被删除。照片和 PDF 附件未做此过滤，仍可能包含身份信息，发送前应确认。

报告识别、指标趋势分析和标准标签推荐共用服务端维护的提示词配置文件。默认路径为 `backend/deploy/config/model-prompts.json`，可通过 `HEALTHYKEEP_PROMPTS` 指定其他路径。更新提示词后重启 HealthyKeep 业务服务即可生效。

个人模型密钥的服务端接口按成员和提供商隔离；已配置个人密钥时使用该线路的个人凭据，失败不会自动回退平台额度。未配置或撤销个人密钥时，仅审核通过且平台线路可用的账号可以使用平台额度；否则不能回退到平台线路。请勿在聊天中发送密钥。在 HTTPS Web 入口登录后，从右上角账号菜单进入「个人模型密钥」，选择线路后保存或撤销；模型选择处显示个人密钥或平台额度。个人密钥目录始终提供「ChatGPT (OpenAI API)」（内部线路名 GPT）；保存个人密钥后可使用，既无个人密钥也无可用平台额度时不能调用该线路。端到端验证进度见[交接记录](todo.md)。

启用个人密钥需要可信 HTTPS nginx 终止客户端 TLS，业务端口只允许可信代理访问。参考 [HTTPS nginx 示例](frontend/web/nginx-byok.conf.example)：在受限权限的独立配置文件中设置 `proxy_set_header X-HealthyKeep-Tls`，值与 `process_secrets` 里的 `tls-proxy` 令牌一致，至少 32 字符。库中还没有该记录时，从 `HEALTHYKEEP_TLS_PROXY_TOKEN` 导入一次并删除该环境变量；已有记录以库为准。不得接受客户端传入的同名头。HTTP 代理必须清空该头。个人模型请求经 HTTPS 直连提供商；自定义 `HEALTHYKEEP_PERSONAL_GPT_URL` 或 `HEALTHYKEEP_PERSONAL_DEEPSEEK_URL` 时也必须使用 HTTPS。

当前正整数版本 `HEALTHYKEEP_KEY_VERSION`（默认 1）仍由环境变量提供，它不是密钥。对应的 `HEALTHYKEEP_KEY_MASTER_<n>` 是 64 位十六进制字符串。`process_secrets` 还没有该版本的 `key-master` 记录时，业务进程导入一次：常规扫描 1 到 32，若 `HEALTHYKEEP_KEY_VERSION` 更大则再导入那一版，随后从进程环境删除；已有记录以库为准。保留所有仍被密文引用的旧版本根密钥；注册时生成的成员随机 digest 与根密钥分域派生上传和存储 AES 密钥。存储采用 AES-256-GCM，封装为 12 字节 IV、16 字节 TAG、密文，按成员和提供商关联版本。

服务和轮换工具通过安全环境注入独立的 64 位十六进制随机密钥 `HEALTHYKEEP_PROCESS_WRAPPING_KEY`。此密钥应在数据库外托管并单独备份。进程凭据用该密钥分域派生的密钥加密后写入 `process_secrets`，附加数据为记录名和版本。

轮换时先让所有写入进程使用新的 `HEALTHYKEEP_KEY_VERSION`，并确保新旧根密钥都已在 `process_secrets`（缺行时工具会从同名环境变量导入，不会覆盖已有行），再运行 `python3 backend/tools/rotate-provider-keys.py`。工具先单独提交根密钥导入，再在同一事务中重加密并核验个人表与公共表，全部成功后提交，失败回滚。运行环境需安装 Python 的 `PyMySQL` 和 `cryptography`，并提供 `HEALTHYKEEP_KEY_VERSION`、MySQL 环境变量（可选 CA），以及尚未入库的根密钥。备份并确认所有记录已迁移后再停用旧根密钥。根密钥、代理令牌和提供商密钥不得写入仓库、日志或错误输出。调用 `qpdf` 时子进程只收到 `PATH`。

同日录入可先调用只读的 `POST /api/reports/preview`，查看新增、补全、忽略和冲突，不会保存报告；最终保存时仍重新校验。删除报告需提供当前版本，并清理不再引用的来源文件。

同一成员、同一天的同一规范化原名按一条指标合并：不存在则新增，已有空字段可补全，完全重复忽略。如果原值、单位或参考范围存在不同的非空值，整批返回 409，需打开原报告编辑修正。空名称行忽略；有名称但暂无结果的项目可保留待补。

报告可关联来源文件：保存原件及 JPEG 缩略图，并将识别或录入的指标关联到来源。相同成员的相同原件按完整字节的 SHA-256 去重，数据库以成员和摘要的唯一索引约束；不同成员的文件各自隔离。PDF 整包上传前客户端先查询摘要，发现已有原件时可选择跳过或再次识别；再次识别复用原件，不再上传原件和分页，并建立独立草稿与页面快照。原件列表按文件编号合并展示，指标仍保留各自的来源编号。编辑报告时可按来源批量移除对应指标。

指标可携带来源文件及 `sourcePage` 页码。共享 Vue 客户端和桌面工具在上传时用 `pdf-lib` 从原件依次复制页面，直接写出独立的单页 PDF，保留页面尺寸和旋转方向。新原件和各页分别上传，全部入库后才能用于识别或关联报告；复用已有 PDF 时使用该来源的页面快照。查看某一页时按成员、来源和页码读取 `source_pages`。旧客户端只上传原件，或拆出的单页超过 8 MiB 上传限制时，服务端在录入阶段完成拆页。

已有数据库升级时，先备份并停止所有业务写入进程，确保 `source_pages` 和 `source_page_uploads` 表已创建，并配置上述 MySQL 环境变量，安装 Python 的 `PyMySQL`、`qpdf` 和 `prlimit`，再执行 `python3 backend/tools/backfill-source-pages.py`。该离线工具逐来源事务补齐缺页，保留已有页面并跳过仍在上传中的来源，可重复执行；非零退出表示存在失败，排除原因并重跑至成功后再启动新版本。工具还单独报告跳过的未完成上传数量；这些来源须待上传恢复或按暂存规则清理，不能视为已补齐。工具只报告计数，不打印档案内容。

模型未提供页码或识别结果页码不一致时不猜测页码：指标入口从第 1 页开始单页浏览并提示未记录来源页码，可前后翻页；图片使用第一页。查看器可显式下载完整原件。移动端可点击「本次报告的导入原件」整行展开，再点击文件行查看原件。

在「照片 / PDF 识别录入」可多选 JPEG、PNG、WebP 照片，也可与 PDF 加入同一批次。一次或分次添加均可，每批累计最多 10 份，每份最多 8 MiB。每份原件单独存档。常规报告的识别副本以约 100 KB 为目标，优先压缩图片并保留 PDF 文字层。CT 或核磁照片可逐张勾选「保留原图」，同批的普通文件仍按常规方式处理。在桌面增强工具选择文字模型时，可核对本机 OCR 或粘贴的报告文字，授权后发送文字。

服务逐份独立解析两次，遇到分歧最多复核一次，日期和性别也参与核对。性别无法确认时记为未知。公共模型额度仅供审核通过的账号使用，按成员和线路计算，每天识别 12 次、分析 5 次，每次实际模型请求计一次。个人模型使用提供商的额度。体检日期上限与额度切换均按北京时间计算。AI 推荐标准仅提供适用于该报告性别的项目，通用项目仍适用于男女。

个人 GPT 线路可发送内联 PDF 和图片，所选个人模型须支持文件输入；平台 GPT 须开启 `HEALTHYKEEP_GPT_DOCUMENTS=1` 并由上游支持相同的 Chat Completions 文件格式。个人 DeepSeek 和平台 DeepSeek 均可用 `deepseek-flash` 识别文件。JPEG、PNG、WebP 图片内联发送。每份 PDF 只向提供商上传一次，按富版式解析并设置一小时到期。独立识别与复核复用同一文件 ID，结束后通过框架 HTTP 客户端发送无正文 DELETE 清理文件。提供商的 PDF 解析按页收费。

同一份 PDF 的单次草稿中，同名同单位且结果、参考范围数值等价的重复项会合并，例如虚构指标“示例浓度”的 `12.00` 与 `12.0`、`10.0～15.0 mg/L` 与 `10~15 mg/L`。保留首条原文和首个有效页码；旧待确认草稿读取时也适用。结果、单位、参考上下界、比较符或范围附带的文字有实际差异时保留供核对，不能自动覆盖。不同原件仍按原有同日归档规则处理，不跨来源应用新增的参考范围等价规则。

同意发送后，每份照片或 PDF 都会获得自己的来源编号。服务接收识别请求后，返回档案不影响已启动的任务。成功结果按来源保存到「核对未确认表单」，同一成员重新登录后可逐份核对、保存或丢弃。确认保存时才写入正式报告，同一天的多份表单按现有的指标合并和冲突规则处理。删除草稿会保留仍被正式报告引用的原件。服务进程重启后，已保存的草稿仍可读取，进行中的识别任务需要重新提交。请勿将文件、表单内容或凭据写入日志。

批次按服务下发的 `importConcurrency` 并发处理，当前全服务最多同时识别 3 份。空出的名额会由队列自动补位，等待名额不消耗模型额度。每份文件独立显示状态，失败项可单独重试。留在批次中核对一份草稿时，其他文件可以继续。退出批次后，尚未将识别请求提交给服务的文件需要重新选择。

识别请求使用同一个 POST 接口：Web 通过 `Accept: text/event-stream` 协商 SSE 实时进度，普通 JSON 客户端仍可使用原有响应。模型增量只向客户端报告识别阶段和输出活动时间，不展示模型增量内容；连续 100 秒无实际输出会超时，每轮最多等待 5 分钟。旧的非流式个人模型接口超时为 75 秒。

档案工作台的「查看历史记录」和「核对未确认表单」按钮在有记录时显示数量。点击「查看历史记录」后，子页显示按编号、日期和标题组成的全量清单。选择一条才读取完整正文，返回清单时保留原位置，读取失败可单独重试。点击「核对未确认表单」可逐份核对照片或 PDF 的草稿。

最近两次体检摘要与单项指标趋势都会先查当前账号、模型及所选数据的分析历史。已有摘要时可选「查看历史摘要」或「重新生成摘要」，指标趋势对应「查看上次分析」和「重新分析」。查看只读取已保存的正文。重新生成前需同意发送，成功后记录新版本。可从「查看历史记录」打开每一版，也可在列表或详情中按标题和生成时间确认删除自己的某一版分析。原始体检报告与其他版本继续保留。

每个指标可以展开截至所选日期的历史曲线和原值表；从趋势页返回档案时保留此前报告位置。趋势分析有三个范围：默认仅当前指标历史；可加上所选日期同一导入文件的指标；或加上所选日期整份报告的指标。切换范围或日期会重置同意，发送前预览日期、项目名、原值、单位和参考范围，不发送文件或 ID。服务器从本人的记录构造输入；提示词要求说明偏离可能的影响，区分指标本身影响与可能提示的情况，结合程度和持续时间作有条件的描述。按成员、模型、提示词和数据内容缓存，同一输入重复查看可复用结果。


## 一套 Vue 客户端

`frontend/client` 使用 Vue 3 与 uni-app 编译网页、微信小程序和 Android、iOS 打包资源。首页的「进入体检档案」打开登录或已登录档案。手工录入、照片与 PDF 混合批量录入、草稿核对、报告原件预览、历史趋势和 AI 分析、历史目录、标准库、账号审核及个人模型密钥都在共享客户端。标准库写入与账号审核由服务端核对管理员身份。

- **网页**　默认入口 `/` 和 `/mobile/` 指向同一份 H5 构建。浏览器可本地 OCR 核对文字，在新窗口预览来源文件。桌面增强工具位于 `/desktop.html`，与默认页复用同源登录。
- **微信**　「从聊天选择 PDF」直接选择聊天中的 PDF，「照片或聊天文件」可添加照片或聊天文件。两个入口可分次向同一批追加。使用微信文档和图片预览。支持加密存储的微信版本能记密码并恢复登录。个人主体使用编译出的原生小程序页面。
- **Android / iOS**　App 调用系统文档选择器、相机或相册，并通过设备文档和图片预览打开来源。现阶段可只记账号或不保存，令牌保存在本次进程内存。微信和 App 可将报告原件提交文档模型，收到草稿后人工核对。

```sh
npm --prefix frontend/client ci
npm --prefix frontend/web ci
npm --prefix frontend/web run build
npm --prefix frontend/client run build:mp-weixin
npm --prefix frontend/client run build:app
```

Web 构建将 H5 和桌面工具一起放入 `frontend/web/dist`。微信代码生成至 `frontend/wechat/miniapp/generated`，首次构建会从游客模板创建本机项目配置。微信开发者工具导入 `frontend/wechat`，已有的 AppID 和调试设置会保留。App 资源生成至 `frontend/client/dist/build/app`，签名、安装和设备验收仍需在 Android、iOS 设备完成。既有 Capacitor 工程保留给历史壳工程使用。

打包时用 `--api-base-url` 传入本次发布的 HTTPS 服务地址，支持域名和端口。下例为故意不可达的虚构域名，验收弱网或断网提示时可以直接使用。测试包、正式包和内网包分别换成设备可访问的地址。

```sh
npm --prefix frontend/web run build -- --api-base-url=https://archive.example.invalid
npm --prefix frontend/client run build:mp-weixin -- --api-base-url=https://archive.example.invalid
npm --prefix frontend/client run build:app -- --api-base-url=https://archive.example.invalid
```

命令行参数优先于环境变量 `VITE_API_BASE_URL`，微信模拟器也使用显式指定的地址。两者都省略时，网页访问同源 API，只有微信开发版模拟器自动连接本机 WSL 预览。手机需要带有实际服务地址的安装包，微信后台还需配置合法请求和下载域名。网页资源和 API 分属不同域名时，API 入口需允许该网页来源跨域访问。不同显式服务地址分别保存本机登录偏好与凭据。构建与验收步骤见[业务回归手册](docs/testing.md)。

业务 API 成功时返回 JSON 对象；错误以 HTTP 状态码和 UTF-8 纯文本说明返回。
