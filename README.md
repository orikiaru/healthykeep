# HealthyKeep · 家庭体检档案

HealthyKeep 提供家庭成员的体检档案。网页默认入口、微信小程序和 App 使用同一个 Vue 3 uni-app 客户端，业务后端使用 C++、openidea 和 MySQL 8。服务只在 Linux 部署和回归。运行接口回归、浏览器测试和发布后只读检查，请参阅[业务回归手册](docs/testing.md)。既往验证记录见[交接记录](todo.md)。

## 构建与数据库初始化

在 Linux 仓库根目录执行以下命令。准备 CMake 3.20+、C++20 编译器、Python、MySQL 8、Redis、PATH 中的 `qpdf` 和 `prlimit` 及 openidea 构建所需依赖。

```sh
cmake -S . -B build/service -DCMAKE_BUILD_TYPE=Release
cmake --build build/service --target healthykeep
```

档案服务固定使用单线程调度业务协程。长时间等待模型响应时协程会让出执行权，同步 MySQL 调用由框架的阻塞池执行。

根目录 CMake 是构建入口，`backend/CMakeLists.txt` 是兼容旧入口的 shim。可执行文件为 `backend/deploy/bin/healthykeep`。配置阶段从 `vendor/openidea` 复制框架到 `backend/.framework`，并从协议源生成模块和 SQL。先在 MySQL 8 中创建空库和可访问该库的业务账号，再将 `backend/module/mysql_script` 中由 `db.proto` 与 `report.proto` 导出的应用表 SQL 逐个导入该库。账号与审核状态保存在 MySQL，令牌保存在 Redis。例如，使用已配置身份的 MySQL 客户端：

```sh
mysql -e "CREATE DATABASE IF NOT EXISTS healthykeep CHARACTER SET utf8mb4"
for sql in backend/module/mysql_script/*.sql; do
  mysql --database=healthykeep < "$sql" || break
done
```

以上循环仅用于空库初始化。已有部署先备份并核对结构，按部署版本差异增量导入生成的 `provider_keys.sql`、`report_metrics.sql`、`source_pages.sql`、`analysis_history.sql`、`pending_imports.sql` 和 `model_route_usage.sql`，不要重复执行全量初始化；检查命令退出状态和错误。再执行 `backend/tools/backfill-analysis-history.sql` 回填已有分析历史，检查退出状态；先确认生成目录包含所有所需 SQL。本项目不兼容或迁移原 SQLite 数据。

将上一版业务库升级到摘要和趋势版本管理时，先备份并选定当前使用的库。使用已配置身份的 MySQL 客户端，从仓库根目录增量导入本次新增的表。

```sh
mysql --database="${HEALTHYKEEP_MYSQL_DATABASE:-healthykeep}" < backend/module/mysql_script/analysis_heads.sql
```

导入成功后切换业务程序。旧分析正文和历史编号继续保留，重新生成成功后，新表指向该组输入的最新版本。

设置业务进程环境变量：`HEALTHYKEEP_MYSQL_HOST`（默认 `127.0.0.1`）、`HEALTHYKEEP_MYSQL_PORT`（默认 `3306`）、`HEALTHYKEEP_MYSQL_DATABASE`（默认 `healthykeep`）、必填的 `HEALTHYKEEP_MYSQL_USER`、`HEALTHYKEEP_MYSQL_PASSWORD` 和可选的 `HEALTHYKEEP_MYSQL_CA`（CA 文件路径）。通过安全的环境注入方式提供密码。 Redis 地址、端口和超时在 `backend/deploy/config/healthykeep.toml` 的 `[RedisClient]` 中配置；如实例启用认证，通过安全的环境注入方式设置 `HEALTHYKEEP_REDIS_PASSWORD`。部署时应使用专用 Redis 并限制网络访问。

## 账号与管理员

成员使用账号和密码注册，注册后须等待管理员审核通过才能登录。登录后令牌保存在 Redis，每次访问通过 GETEX 滑动续期（默认 30 分钟），并核对 MySQL 中的账号状态、随机盐和会话版本；空库重建后需重新登录。退出时撤销当前令牌，修改密码后所有会话失效，须重新登录。部署初始化时，先通过注册 API 创建待审核账号，再由部署管理员通过私有数据库连接按该用户名条件更新 `accounts` 的 `status` 和 `is_admin`。操作前先核对该用户名仅对应目标账号，执行后确认恰好一行受影响；不要提交真实账号名或连接凭据。管理员在账号菜单的「账号审核」页面通过或拒绝注册申请。审核期间公网试用入口已关闭。浏览器登录默认只记账号，也可选择不保存或记住账号和密码。选择记住密码时，浏览器使用不可导出的 Web Crypto 密钥加密并存入 IndexedDB；令牌与账密偏好独立。HTTPS 下令牌同样加密保存，使用本机 HTTP 开发入口时，令牌存放在同源 IndexedDB，每次操作仍由 Redis 校验。HTTP 下记住密码会降级为只记账号。浏览器禁用存储时，登录状态仅在当前页面有效；改密后清除已保存的旧密码。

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

浏览器打开 http://127.0.0.1:8765。该开发服务默认监听本机 8765，把 `/api/` 转发到本机 8766；可分别通过 `HEALTHYKEEP_WEB_PORT` 和 `HEALTHYKEEP_API_PORT` 调整。生产环境应部署 `frontend/web/dist` 静态资源（参见 `frontend/web/nginx.conf.example`），由 Web 入口把 `/api/` 转发至业务服务。Linux 的 HTTP 17011 试用入口在审核期间已停止，业务 HTTP、MySQL 和 Redis 都仅监听回环地址。`/` 和 `/mobile/` 打开同一个跨端页面，`/desktop.html` 打开桌面增强工具。微信开发者工具导入 `frontend/wechat`。正式设备访问通过构建时的 `VITE_API_BASE_URL` 指向有效的 HTTPS 服务，微信后台还需配置 request 合法域名。审核期间公网入口仍关闭，真机验证尚未完成。

## 模型转发

档案页右上角显示账号和角色。账号菜单提供改密、个人模型密钥和退出功能，管理员还可审核账号。

已审核成员可浏览按大分组组织的小项目。管理员可创建标准、追加或撤回自定义关键词。已存报告再次打开时会按当前规则匹配，明细保留医院的原始项目名、数值、单位和参考范围。

每份体检报告各自记录体检人性别（男、女或未知）。指标标准的 `sexScope` 可设为通用、男性或女性，默认通用；管理员维护适用范围。查看和匹配报告时按该份报告的性别筛选标准，未知性别使用通用标准；没有匹配标准的原始项目仍保留。未提供性别时按未知处理。

管理员可以手工输入关键词和可选单位，也可以从本人的未匹配项目开始。点击「AI 推荐标签」后，服务会把关键词、单位及标准目录发给所选模型。推荐结果供管理员核对，保存后才成为全局匹配规则。关键词冲突时项目保留原名待核对。管理员也可在标准库选择「批量归类」，查看当前档案的未匹配项目，本地严格匹配项可使用「选择全部可采用建议」，逐项核对目标、单位和适用性别后确认保存。存在同名不同单位或同报告归类歧义时需人工核对；保存逐项执行，失败项可修改重试。对尚无建议的项目选择模型并明确同意后，才会逐项发送检查名称、单位、体检人性别和适用标准目录请求 AI 推荐；每项可能消耗一次额度。推荐需勾选确认后才保存，并影响所有成员共用的标准库。

内置平台线路向本机转发服务的 `/v1/chat/completions` 发请求；平台模型提供商密钥配置到转发进程。`backend/deploy/relay.yaml` 提供 LiteLLM Proxy 的线路示例：

```sh
python -m pip install 'litellm[proxy]'
litellm --config backend/deploy/relay.yaml --host 127.0.0.1 --port 4000
```

为转发进程安全注入 `DEEPSEEK_API_KEY` 或 `OPENAI_API_KEY`。业务服务的 `HEALTHYKEEP_RELAY_PORT` 默认为 4000，`HEALTHYKEEP_DEEPSEEK_MODEL` 默认为 `family-deepseek`。设置 `HEALTHYKEEP_GPT_MODEL` 后开放 GPT 线路。能直接接收内联 PDF 和图片的兼容转发可启用 `HEALTHYKEEP_GPT_DOCUMENTS=1` 或 `HEALTHYKEEP_DEEPSEEK_DOCUMENTS=1`。

可通过 `HEALTHYKEEP_MODEL_ROUTES` 指向 JSON 文件，添加多个 Chat Completions 兼容线路。以下无密钥示例使用占位的 HTTPS 平台转发地址；部署前替换为实际可访问、校验证书并由转发端注入平台凭据的地址。个人地址须为所选兼容提供商的 HTTPS 聊天端点，模型名须由该端点支持。业务进程和代理应信任上游证书；测试或私有 CA 可使用 `HEALTHYKEEP_PERSONAL_CA` 指向 CA 文件。

```json
{
  "routes": [
    {
      "id": "ClinicA",
      "platformUrl": "https://relay.example.com/clinic-a/v1/chat/completions",
      "platformModel": "clinic-a-model",
      "personalUrl": "https://api.openai.com/v1/chat/completions",
      "personalModel": "gpt-4.1-mini",
      "documents": true
    },
    {
      "id": "ClinicB",
      "platformUrl": "https://relay.example.com/clinic-b/v1/chat/completions",
      "platformModel": "clinic-b-model",
      "personalUrl": "https://api.example.com/v1/chat/completions",
      "personalModel": "compatible-model",
      "documents": false
    }
  ]
}
```

```sh
export HEALTHYKEEP_MODEL_ROUTES=/etc/healthykeep/model-routes.json
```

`id` 为 1–32 个 ASCII 字母、数字、连字符或下划线，作为界面显示名、密钥和用量的稳定标识；ID 忽略大小写后不得重复，也不得与内置 `DeepSeek`、`GPT` 重名，冲突会使启动失败。不要在 URL 或配置文件中写入密钥。`documents` 表示该线路的平台和个人端点都接受兼容的内联 PDF 和图片；仅在两者都支持时启用。配置在启动时读取，修改后重启。更换线路的地址或模型时保留 ID 会继续使用该 ID 下已存的个人密钥和当天额度；需新隔离时使用新 ID。内置线路仍沿用原有环境变量和默认行为。

平台额度使用 DeepSeek 原生文件识别时，先在同一回环端口配置下列三条路由，再为 HealthyKeep 业务服务设置 `HEALTHYKEEP_DEEPSEEK_FILE_RELAY=1`。转发仅供可信本机进程使用，向固定的 DeepSeek HTTPS 上游注入平台密钥并校验证书。聊天路由须逐块转发 SSE，使用 nginx 时设置 `proxy_buffering off`。

| 本机路由 | DeepSeek HTTPS 上游 |
| --- | --- |
| `POST /deepseek/files` | `POST https://api.deepseek.com/files` |
| `DELETE /deepseek/files/{id}` | `DELETE https://api.deepseek.com/files/{id}` |
| `POST /deepseek/chat/completions` | `POST https://api.deepseek.com/v1/chat/completions` |

每位成员的每条平台线路每天最多有 12 次识别模型调用，每次调用原子计数。服务先校验单份原件最多 8 MiB，在上传 PDF 到模型提供商前预留首轮额度。已用完额度返回 429。识别通常用两次调用，有分歧时再用一次。转发上传端点还需为 multipart 请求头和表单字段留出空间。

升级到线路额度版本时，先备份并增量导入 `model_route_usage.sql`，再统一切换所有业务写入进程；新旧版本不要同时处理模型请求。每条线路当天首次计数时继承该成员旧版同用途当日共享用量，避免升级重置额度；后续按线路分别计数，北京时间次日开始独立计算。保留旧 `usage` 和 `recognition_usage` 表供升级当天继承。

报告识别、指标趋势分析和标准标签推荐共用服务端维护的提示词配置文件。默认路径为 `backend/deploy/config/model-prompts.json`，可通过 `HEALTHYKEEP_PROMPTS` 指定其他路径。更新提示词后重启 HealthyKeep 业务服务即可生效。

个人模型密钥的服务端接口按成员和提供商隔离；已配置个人密钥时使用该线路的个人凭据，失败不会自动回退平台额度。未配置时仍使用平台转发线路。HTTP 17011 不支持管理个人密钥，也不能使用已配置的个人模型；请勿在聊天中发送密钥。在 HTTPS Web 入口登录后，从右上角账号菜单进入「个人模型密钥」，选择线路后保存或撤销；模型选择处显示个人密钥或平台额度。个人密钥目录始终提供「ChatGPT (OpenAI API)」（内部线路名 GPT）；保存个人密钥后可使用，既无个人密钥也无平台配置时不显示为可调用线路。端到端验证进度见[交接记录](todo.md)。

启用个人密钥需要可信 HTTPS nginx 终止客户端 TLS，业务端口只允许可信代理访问。参考 [HTTPS nginx 示例](frontend/web/nginx-byok.conf.example)：在受限权限的独立配置文件中设置 `proxy_set_header X-HealthyKeep-Tls`，值与业务进程的 `HEALTHYKEEP_TLS_PROXY_TOKEN` 一致，至少 32 字符；不得接受客户端传入的同名头。HTTP 代理必须清空该头。个人模型请求经 HTTPS 直连提供商；自定义 `HEALTHYKEEP_PERSONAL_GPT_URL` 或 `HEALTHYKEEP_PERSONAL_DEEPSEEK_URL` 时也必须使用 HTTPS。

通过安全环境注入设置当前正整数版本 `HEALTHYKEEP_KEY_VERSION`（默认 1）和对应 `HEALTHYKEEP_KEY_MASTER_<n>`（64 位十六进制字符串）。保留所有仍被密文引用的旧版本根密钥；注册时生成的成员随机 digest 与根密钥分域派生上传和存储 AES 密钥。存储采用 AES-256-GCM，封装为 12 字节 IV、16 字节 TAG、密文，按成员和提供商关联版本。轮换时先切换所有写入进程到新版本，保留新旧根密钥，再运行 `python3 backend/tools/rotate-provider-keys.py`；工具逐条重加密并核验。运行环境需安装 Python 的 `PyMySQL` 和 `cryptography`，安全注入 `HEALTHYKEEP_KEY_VERSION`、新旧 `HEALTHYKEEP_KEY_MASTER_<n>` 和上文 MySQL 环境变量（可选 CA）；备份并确认所有记录已迁移后再停用旧根密钥。根密钥、代理令牌和提供商密钥不得写入仓库、日志或错误输出。

同一成员、同一天的同一规范化原名按一条指标合并：不存在则新增，已有空字段可补全，完全重复忽略。如果原值、单位或参考范围存在不同的非空值，整批返回 409，需打开原报告编辑修正。空名称行忽略；有名称但暂无结果的项目可保留待补。

报告可关联来源文件：保存原件及 JPEG 缩略图，并将识别或录入的指标关联到来源。相同成员上传的相同原件按 SHA-256 去重；不同成员的文件各自隔离。编辑报告时可按来源批量移除对应指标。

指标可携带来源文件及 `sourcePage` 页码。从指标入口查看 PDF 时，服务首次按需调用 `qpdf` 截取单页并缓存到 `source_pages`，后续复用缓存；单页访问沿用原件的成员授权。模型未提供页码或识别结果页码不一致时不猜测页码：指标入口从第 1 页开始单页浏览并提示未记录来源页码，可前后翻页；图片使用第一页。查看器可显式下载完整原件。

在「照片 / PDF 识别录入」可多选 JPEG、PNG、WebP 照片，也可与 PDF 加入同一批次。一次或分次添加均可，每批累计最多 10 份，每份最多 8 MiB。每份原件单独存档。常规报告的识别副本以约 100 KB 为目标，优先压缩图片并保留 PDF 文字层。CT 或核磁照片可逐张勾选「保留原图」，同批的普通文件仍按常规方式处理。在桌面增强工具选择文字模型时，可核对本机 OCR 或粘贴的报告文字，授权后发送文字。

服务逐份独立解析两次，遇到分歧最多复核一次，日期和性别也参与核对。性别无法确认时记为未知。平台额度按成员和线路计算，每天识别 12 次、分析 5 次，每次实际模型请求计一次。个人模型使用提供商的额度。体检日期上限与额度切换均按北京时间计算。AI 推荐标准仅提供适用于该报告性别的项目，通用项目仍适用于男女。

个人 GPT 线路可发送内联 PDF 和图片，所选个人模型须支持文件输入；平台 GPT 须开启 `HEALTHYKEEP_GPT_DOCUMENTS=1` 并由转发端支持相同的 Chat Completions 文件格式。个人 DeepSeek 和开启原生文件转发的平台 DeepSeek 均可用 `deepseek-flash` 识别文件。JPEG、PNG、WebP 图片内联发送。每份 PDF 只向提供商上传一次，按富版式解析并设置一小时到期。独立识别与复核复用同一文件 ID，结束后通过框架 HTTP 客户端发送无正文 DELETE 清理文件。提供商的 PDF 解析按页收费。

同一份 PDF 的单次草稿中，同名同单位且结果、参考范围数值等价的重复项会合并，例如 `0.460` 与 `0.46`、`0.40～0.50 L/L` 与 `0.4~0.5 L/L`。保留首条原文和首个有效页码；旧待确认草稿读取时也适用。结果、单位、参考上下界、比较符或范围附带的文字有实际差异时保留供核对，不能自动覆盖。不同原件仍按原有同日归档规则处理，不跨来源应用新增的参考范围等价规则。

同意发送后，每份照片或 PDF 都会获得自己的来源编号。服务接收识别请求后，返回档案不影响已启动的任务。成功结果按来源保存到「核对未确认表单」，同一成员重新登录后可逐份核对、保存或丢弃。确认保存时才写入正式报告，同一天的多份表单按现有的指标合并和冲突规则处理。删除草稿会保留仍被正式报告引用的原件。服务进程重启后，已保存的草稿仍可读取，进行中的识别任务需要重新提交。请勿将文件、表单内容或凭据写入日志。

批次按服务下发的 `importConcurrency` 并发处理，当前全服务最多同时识别 3 份。空出的名额会由队列自动补位，等待名额不消耗模型额度。每份文件独立显示状态，失败项可单独重试。留在批次中核对一份草稿时，其他文件可以继续。退出批次后，尚未将识别请求提交给服务的文件需要重新选择。

识别请求使用同一个 POST 接口：Web 通过 `Accept: text/event-stream` 协商 SSE 实时进度，普通 JSON 客户端仍可使用原有响应。模型增量只向客户端报告识别阶段和输出活动时间，不展示模型增量内容；连续 100 秒无实际输出会超时，每轮最多等待 5 分钟。旧的非流式个人模型接口超时为 75 秒。

档案工作台的「查看历史记录」和「核对未确认表单」按钮在有记录时显示数量。点击「查看历史记录」后，子页显示按编号、日期和标题组成的全量清单。选择一条才读取完整正文，返回清单时保留原位置，读取失败可单独重试。点击「核对未确认表单」可逐份核对照片或 PDF 的草稿。

最近两次体检摘要与单项指标趋势都会先查当前账号、模型及所选数据的分析历史。已有摘要时可选「查看历史摘要」或「重新生成摘要」，指标趋势对应「查看上次分析」和「重新分析」。查看只读取已保存的正文。重新生成前需同意发送，成功后记录新版本，旧正文仍可从「查看历史记录」打开。

每个指标可以展开截至所选日期的历史曲线和原值表。趋势分析有三个范围：默认仅当前指标历史；可加上所选日期同一导入文件的指标；或加上所选日期整份报告的指标。切换范围或日期会重置同意，发送前预览日期、项目名、原值、单位和参考范围，不发送文件或 ID。服务器从本人的记录构造输入；提示词要求说明偏离可能的影响，区分指标本身影响与可能提示的情况，结合程度和持续时间作有条件的描述。按成员、模型、提示词和数据内容缓存，同一输入重复查看可复用结果。


## 一套 Vue 客户端

`frontend/client` 使用 Vue 3 与 uni-app 编译网页、微信小程序和 Android、iOS 打包资源。首页的「进入体检档案」打开登录或已登录档案。手工录入、照片与 PDF 混合批量录入、草稿核对、报告原件预览、历史趋势和 AI 分析、历史目录、标准库、账号审核及个人模型密钥都在共享客户端。标准库写入与账号审核由服务端核对管理员身份。

- **网页**　默认入口 `/` 和 `/mobile/` 指向同一份 H5 构建。浏览器可本地 OCR 核对文字，在新窗口预览来源文件。桌面增强工具位于 `/desktop.html`，与默认页复用同源登录。
- **微信**　「选择照片或 PDF」从聊天文件中多选，「选择照片」从相册或相机添加。两个入口可分次向同一批追加。使用微信文档和图片预览。支持加密存储的微信版本能记密码并恢复登录。个人主体使用编译出的原生小程序页面。
- **Android / iOS**　App 调用系统文档选择器、相机或相册，并通过设备文档和图片预览打开来源。现阶段可只记账号或不保存，令牌保存在本次进程内存。微信和 App 可将报告原件提交文档模型，收到草稿后人工核对。

```sh
npm --prefix frontend/client ci
npm --prefix frontend/web ci
npm --prefix frontend/web run build
npm --prefix frontend/client run build:mp-weixin
npm --prefix frontend/client run build:app
```

Web 构建将 H5 和桌面工具一起放入 `frontend/web/dist`。微信代码生成至 `frontend/wechat/miniapp/generated`，微信开发者工具导入 `frontend/wechat`。App 资源生成至 `frontend/client/dist/build/app`，签名、安装和设备验收仍需在 Android、iOS 设备完成。既有 Capacitor 工程保留给历史壳工程使用。

打包时用 `--api-base-url` 传入本次发布的 HTTPS 服务地址，支持域名和端口。下例为故意不可达的虚构域名，验收弱网或断网提示时可以直接使用。测试包、正式包和内网包分别换成设备可访问的地址。

```sh
npm --prefix frontend/web run build -- --api-base-url=https://archive.example.invalid
npm --prefix frontend/client run build:mp-weixin -- --api-base-url=https://archive.example.invalid
npm --prefix frontend/client run build:app -- --api-base-url=https://archive.example.invalid
```

命令行参数优先于环境变量 `VITE_API_BASE_URL`，微信模拟器也使用显式指定的地址。两者都省略时，网页访问同源 API，只有微信开发版模拟器自动连接本机 WSL 预览。手机需要带有实际服务地址的安装包，微信后台还需配置合法请求和下载域名。网页资源和 API 分属不同域名时，API 入口需允许该网页来源跨域访问。不同显式服务地址分别保存本机登录偏好与凭据。构建与验收步骤见[业务回归手册](docs/testing.md)。

业务 API 成功时返回 JSON 对象；错误以 HTTP 状态码和 UTF-8 纯文本说明返回。
