# HealthyKeep · 家庭体检档案

HealthyKeep 提供家庭成员的体检档案。Web 和微信小程序是独立客户端，业务后端使用 C++、openidea 和 MySQL 8。Linux 和 Windows 的单线程、多线程构建及真实 MySQL、HTTP 测试均已通过；版本冲突测试使用过期版本，模型转发使用模拟服务，真实 DeepSeek 和 GPT 线路仍待验证。其他待办见 [交接记录](todo.md)。

## 构建与数据库初始化

在仓库根目录执行，准备 CMake 3.20+、C++20 编译器、Python、MySQL 8 及 openidea 构建所需依赖。Windows 使用 Visual Studio 开发环境：

```powershell
cmake -S . -B build/service
cmake --build build/service --config Release
```

默认使用单线程调度；配置时可添加 `-DOI_IPC_SINGLE_THREAD=OFF` 选择多线程。

根目录 CMake 是构建入口，`backend/CMakeLists.txt` 是兼容旧入口的 shim。Unix 的可执行文件为 `backend/deploy/bin/healthykeep`；Visual Studio 的编译数据库位于构建目录的 `clangd` 子目录。配置阶段从 `vendor/openidea` 复制框架到 `backend/.framework`，并从协议源生成模块和 SQL。先在 MySQL 8 中创建空库和可访问该库的业务账号，再将 `backend/module/mysql_script` 中的六个 SQL 文件逐个导入该库。例如，使用已配置身份的 MySQL 客户端：

```powershell
mysql -e "CREATE DATABASE IF NOT EXISTS healthykeep CHARACTER SET utf8mb4"
Get-ChildItem backend/module/mysql_script/*.sql | ForEach-Object { Get-Content -Raw $_.FullName | mysql --database=healthykeep }
```

导入时检查每个命令的退出状态和错误；已有表结构与协议不兼容时先备份并处理差异。原用户 SQLite 不会自动迁移，保留原库，待迁移方案及核对完成后再处理。

设置业务进程环境变量：`HEALTHYKEEP_MYSQL_HOST`（默认 `127.0.0.1`）、`HEALTHYKEEP_MYSQL_PORT`（默认 `3306`）、`HEALTHYKEEP_MYSQL_DATABASE`（默认 `healthykeep`）、必填的 `HEALTHYKEEP_MYSQL_USER`、`HEALTHYKEEP_MYSQL_PASSWORD` 和可选的 `HEALTHYKEEP_MYSQL_CA`（CA 文件路径）。通过安全的环境注入方式提供密码。

## 创建成员访问码

在私密的 MySQL 会话中执行以下 SQL，将成员名称替换为实际名称。它生成 32 个随机字节，编码为 43 字符的无填充 base64url 访问码；数据库只存储访问码的 SHA-256 小写十六进制摘要。最后的查询显示一次访问码，请安全交给该成员并妥善保管；SQL 客户端或终端的历史和日志也应受到保护。

```sql
SET @member_name = '成员名称';
SET @credential = REPLACE(REPLACE(REPLACE(TO_BASE64(RANDOM_BYTES(32)), '+', '-'), '/', '_'), '=', '');
INSERT INTO members (name, digest) VALUES (@member_name, LOWER(SHA2(@credential, 256)));
SELECT @credential AS member_credential;
SET @credential = NULL;
```

同名成员受唯一索引约束；此示例用于创建新成员。访问码持有人可访问相应成员档案，切勿将访问码、数据库或个人报告提交到仓库。

## 本地运行

在仓库根目录启动后端，默认监听 `127.0.0.1:8766`：

```powershell
.\backend\deploy\bin\Release\healthykeep.exe --config backend/deploy/config/healthykeep.toml
```

先构建 Vue 页面，再启动独立 Web 静态资源和同源转发服务：

```powershell
npm --prefix frontend/web ci
npm --prefix frontend/web run build
node frontend/web/dev-server.mjs
```

浏览器打开 http://127.0.0.1:8765。该开发服务默认监听本机 8765，把 `/api/` 转发到本机 8766；可分别通过 `HEALTHYKEEP_WEB_PORT` 和 `HEALTHYKEEP_API_PORT` 调整。生产环境应部署 `frontend/web/dist` 静态资源（参见 `frontend/web/nginx.conf.example`），通过 HTTPS 入口把 `/api/` 转发至业务服务。微信小程序位于 `frontend/wechat`，真机接入需配置 HTTPS 合法域名和客户端地址。

## 模型转发

业务服务向本机转发服务的 `/v1/chat/completions` 发请求；模型提供商密钥只配置到转发进程。`backend/deploy/relay.yaml` 提供 LiteLLM Proxy 的线路示例：

```powershell
python -m pip install 'litellm[proxy]'
litellm --config backend/deploy/relay.yaml --host 127.0.0.1 --port 4000
```

为转发进程安全注入 `DEEPSEEK_API_KEY` 或 `OPENAI_API_KEY`。业务服务的 `HEALTHYKEEP_RELAY_PORT` 默认为 4000，`HEALTHYKEEP_DEEPSEEK_MODEL` 默认为 `family-deepseek`；设置 `HEALTHYKEEP_GPT_MODEL` 后开放 GPT 线路。转发端口只应供可信的本机进程使用。真实模型线路尚待验证。


## 原生应用构建

在 `frontend/web` 目录设置 `VITE_API_BASE_URL` 为业务服务的 HTTPS 根地址，然后运行 `npm run build`。首次执行 `npx cap add android` 或 `npx cap add ios`，以后每次构建后运行 `npx cap sync`，再分别用 Android Studio 或 macOS 上的 Xcode 打开原生工程。原生应用启用了 Capacitor HTTP，API 地址需要设备可访问且证书有效。Android、iOS 构建及设备访问尚待验证。开发时也可运行 `npm run dev`（默认 8765，代理 8766）；端口已占用时会报错。


业务 API 成功时返回 JSON 对象；错误以 HTTP 状态码和 UTF-8 纯文本说明返回。客户端也兼容旧版 JSON `error` 响应。
