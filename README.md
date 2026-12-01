# HealthyKeep · 家庭体检档案

HealthyKeep 提供家庭成员的体检档案。Web 和微信小程序是独立客户端，业务后端使用 C++、openidea 和 MySQL 8。服务只在 Linux 部署和回归。运行接口回归、浏览器测试和发布后只读检查，请参阅[业务回归手册](docs/testing.md)。既往验证记录见[交接记录](todo.md)。

## 构建与数据库初始化

在 Linux 仓库根目录执行，准备 CMake 3.20+、C++20 编译器、Python、MySQL 8、Redis 及 openidea 构建所需依赖：

```sh
cmake -S . -B build/service -DCMAKE_BUILD_TYPE=Release
cmake --build build/service --target healthykeep
```

档案服务固定使用单线程调度业务协程。长时间等待模型响应时协程会让出执行权，同步 MySQL 调用由框架的阻塞池执行。

根目录 CMake 是构建入口，`backend/CMakeLists.txt` 是兼容旧入口的 shim。可执行文件为 `backend/deploy/bin/healthykeep`。配置阶段从 `vendor/openidea` 复制框架到 `backend/.framework`，并从协议源生成模块和 SQL。先在 MySQL 8 中创建空库和可访问该库的业务账号，再将 `backend/module/mysql_script` 中由 `db.proto` 与 `report.proto` 导出的十张应用表 SQL 逐个导入该库。账号与审核状态保存在 MySQL，令牌保存在 Redis。例如，使用已配置身份的 MySQL 客户端：

```sh
mysql -e "CREATE DATABASE IF NOT EXISTS healthykeep CHARACTER SET utf8mb4"
for sql in backend/module/mysql_script/*.sql; do
  mysql --database=healthykeep < "$sql" || break
done
```

本次部署从空库重建，不迁移旧数据。导入时检查每个命令的退出状态和错误。

设置业务进程环境变量：`HEALTHYKEEP_MYSQL_HOST`（默认 `127.0.0.1`）、`HEALTHYKEEP_MYSQL_PORT`（默认 `3306`）、`HEALTHYKEEP_MYSQL_DATABASE`（默认 `healthykeep`）、必填的 `HEALTHYKEEP_MYSQL_USER`、`HEALTHYKEEP_MYSQL_PASSWORD` 和可选的 `HEALTHYKEEP_MYSQL_CA`（CA 文件路径）。通过安全的环境注入方式提供密码。 Redis 地址、端口和超时在 `backend/deploy/config/healthykeep.toml` 的 `[RedisClient]` 中配置；如实例启用认证，通过安全的环境注入方式设置 `HEALTHYKEEP_REDIS_PASSWORD`。部署时应使用专用 Redis 并限制网络访问。

## 账号与管理员

成员使用账号和密码注册，注册后须等待管理员审核通过才能登录。登录后令牌保存在 Redis，每次访问通过 GETEX 滑动续期（默认 30 分钟），并核对 MySQL 中的账号状态、随机盐和会话版本；空库重建后需重新登录。退出时撤销当前令牌，修改密码后所有会话失效，须重新登录。部署初始化时，先通过注册 API 创建待审核账号，再由部署管理员通过私有数据库连接按该用户名条件更新 `accounts` 的 `status` 和 `is_admin`。操作前先核对该用户名仅对应目标账号，执行后确认恰好一行受影响；不要提交真实账号名或连接凭据。管理员在 Web 的账号审核页面通过或拒绝新注册用户。公网试用使用 HTTP，传输未加密，妥善保管账号密码，不要将凭据或个人报告提交到仓库。 Web 登录默认只记账号，也可选择不保存或记住账号和密码。选择记住密码时，浏览器使用不可导出的 Web Crypto 密钥加密并存入 IndexedDB；令牌与账密偏好独立。HTTPS 下令牌同样加密保存，当前 HTTP 试用入口将令牌存放在同源 IndexedDB，每次操作仍由 Redis 校验。HTTP 下记住密码会降级为只记账号。浏览器禁用存储时，登录状态仅在当前页面有效；改密后清除已保存的旧密码。

## 本地运行

在仓库根目录启动后端，默认监听 `127.0.0.1:8766`：

```sh
./backend/deploy/bin/healthykeep --config backend/deploy/config/healthykeep.toml
```

先构建 Vue 页面，再启动独立 Web 静态资源和同源转发服务：

```sh
npm --prefix frontend/web ci
npm --prefix frontend/web run build
node frontend/web/dev-server.mjs
```

浏览器打开 http://127.0.0.1:8765。该开发服务默认监听本机 8765，把 `/api/` 转发到本机 8766；可分别通过 `HEALTHYKEEP_WEB_PORT` 和 `HEALTHYKEEP_API_PORT` 调整。生产环境应部署 `frontend/web/dist` 静态资源（参见 `frontend/web/nginx.conf.example`），由 Web 入口把 `/api/` 转发至业务服务。当前 Linux 试用入口使用 HTTP 17011，业务 HTTP、MySQL 和 Redis 都仅监听回环地址。微信小程序位于 `frontend/wechat`，真机接入需配置 HTTPS 合法域名和客户端地址。

## 模型转发

体检档案和指标标准库共用右上角的账号菜单。点击「用户名 · 角色」可以修改密码或退出，管理员还可以审核账号。从标准库进入账号设置后返回，会保留原来的筛选和编辑内容。

已审核成员可浏览按大分组组织的小项目。管理员可创建标准、追加或撤回自定义关键词。已存报告再次打开时会按当前规则匹配，明细保留医院的原始项目名、数值、单位和参考范围。

每份体检报告各自记录体检人性别（男、女或未知）。指标标准的 `sexScope` 可设为通用、男性或女性，默认通用；管理员维护适用范围。查看和匹配报告时按该份报告的性别筛选标准，未知性别使用通用标准；没有匹配标准的原始项目仍保留。未提供性别时按未知处理。

管理员可以手工输入关键词和可选单位，也可以从本人的未匹配项目开始。点击「AI 推荐标签」后，服务会把关键词、单位及标准目录发给所选模型。推荐结果供管理员核对，保存后才成为全局匹配规则。关键词冲突时项目保留原名待核对。

业务服务向本机转发服务的 `/v1/chat/completions` 发请求；模型提供商密钥只配置到转发进程。`backend/deploy/relay.yaml` 提供 LiteLLM Proxy 的线路示例：

```sh
python -m pip install 'litellm[proxy]'
litellm --config backend/deploy/relay.yaml --host 127.0.0.1 --port 4000
```

为转发进程安全注入 `DEEPSEEK_API_KEY` 或 `OPENAI_API_KEY`。业务服务的 `HEALTHYKEEP_RELAY_PORT` 默认为 4000，`HEALTHYKEEP_DEEPSEEK_MODEL` 默认为 `family-deepseek`；设置 `HEALTHYKEEP_GPT_MODEL` 后开放 GPT 线路。转发端口只应供可信的本机进程使用。仅在转发线路确实支持 PDF 和图片时，为对应模型显式设置 `HEALTHYKEEP_GPT_DOCUMENTS=1` 或 `HEALTHYKEEP_DEEPSEEK_DOCUMENTS=1`。真实模型线路尚待验证。

报告识别、指标趋势分析和标准标签推荐共用服务端维护的提示词配置文件。默认路径为 `backend/deploy/config/model-prompts.json`，可通过 `HEALTHYKEEP_PROMPTS` 指定其他路径。更新提示词后重启 HealthyKeep 业务服务即可生效。

成员自带模型密钥（BYOK）已列入待办。当前服务使用管理员配置的转发线路，HTTP 试用入口不提供成员 API key 录入。请勿在聊天中发送密钥。个人密钥的授权、加密和 HTTPS 接入要求见[需求与交接记录](todo.md)。

同一成员、同一天的同一规范化原名按一条指标合并：不存在则新增，已有空字段可补全，完全重复忽略。如果原值、单位或参考范围存在不同的非空值，整批返回 409，需打开原报告编辑修正。空名称行忽略；有名称但暂无结果的项目可保留待补。

报告可关联来源文件：保存原件及 JPEG 缩略图，并将识别或录入的指标关联到来源。相同成员上传的相同原件按 SHA-256 去重；不同成员的文件各自隔离。编辑报告时可按来源批量移除对应指标。

Web 识别页保留本机 OCR 文字供核对，确认后发送 PDF 或图片附件。常规文件以约 100 KB 为目标，优先压缩图片并保留 PDF 的文字层。CT 和核磁图片单独选择，可按原始清晰度上传。每次最多发送 8 MiB，独立解析两次，遇到分歧最多复核一次。体检日期上限与每日调用额度均按北京时间计算，每日额度在北京时间零点切换。性别也参与两次识别的核对；无法确认时为未知，草稿由本人核对后保存。AI 推荐标准时只提供该报告性别适用的标准；不能仅凭体检人性别将通用项目判为专属项目。

每个指标可以展开截至所选日期的历史曲线和原值表。`POST /api/trend` 接收指标代码、截止日期、模型和本次同意标志。服务器从本人的数据库记录构造模型输入，指示模型按单位区分数据，描述趋势与局限，提供复测或就诊沟通建议。按成员、模型、提示词和数据内容缓存，同一输入重复查看可复用结果。


## 原生应用构建

在 `frontend/web` 目录设置 `VITE_API_BASE_URL` 为业务服务的 HTTPS 根地址，然后运行 `npm run build`。首次执行 `npx cap add android` 或 `npx cap add ios`，以后每次构建后运行 `npx cap sync`，再分别用 Android Studio 或 macOS 上的 Xcode 打开原生工程。原生应用启用了 Capacitor HTTP，API 地址需要设备可访问且证书有效。Android、iOS 构建及设备访问尚待验证。开发时也可运行 `npm run dev`（默认 8765，代理 8766）；端口已占用时会报错。


业务 API 成功时返回 JSON 对象；错误以 HTTP 状态码和 UTF-8 纯文本说明返回。
