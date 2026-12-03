# HealthyKeep 项目指令

开始本项目任务时，完整读取并遵循 [openidea 的 AGENTS.md](vendor/openidea/AGENTS.md)。其中的文档、规则索引、示例和工具路径均相对于 `vendor/openidea/` 解析。

同时枚举 [上游技能目录](vendor/openidea/.agents/skills/) 下全部 `*/SKILL.md`，读取每项技能的说明，按原文的触发条件使用。以当前子模块版本为准。

openidea 是只读依赖。业务模块的设计、生成和接入遵循上游 AGENTS.md 指向的开发文档与 module 示例，应用代码和生成产物放在 HealthyKeep 工程内。

## 微信开发者工具配置

任意目录下的 `project.config.json` 和 `project.private.config.json` 都是本机文件，必须由 Git 忽略，禁止强制暂存。共享配置只维护脱敏模板 `frontend/wechat/project.config.example.json`，AppID 使用 `touristappid`。示例、文档和测试只使用占位值。构建时仅在本机配置缺失时初始化，保留开发者已有设置。

## 模型凭据的硬性限制

- 公共网关和成员个人 API key 只允许在输入、加密或执行请求所需的进程内存中短暂以明文出现。持久化只存经过认证加密的密文及版本，根密钥独立托管。输入框使用密码类型。保存接口只接收加密信封，查询只返回配置状态。上传所需的加密材料必须独立于存储密钥，并通过 HTTPS 签发。
- 严禁将明文 API key 或带凭据的请求头放入源码、环境变量、命令参数、代理配置、日志、错误响应、临时文件、缓存、备份或构建产物。此限制也适用于 tmpfs 和仅属主可读的文件。处理真实凭据的服务与轮换工具须防止进程转储和内存换出。转发代码在内存中添加授权头，只发送到对应线路的可信 HTTPS 上游。
- 只有管理员可以设置、更换或撤销公共网关密钥。个人密钥按已鉴权会话的成员 ID 隔离，每个人只能管理自己的密钥。后端逐次校验权限，前端只显示对应入口。公共与个人使用独立的表和加密域，严禁借用、复制成员的密钥作为公共凭据。个人线路失败时直接报错。
- 回归只使用虚构数据与临时生成的测试凭据。覆盖错误回显、日志和临时配置，按位置和类别报告命中，禁止输出命中的凭据或原始请求头。

## 部署与回归基线

HealthyKeep 服务只部署在 Linux，业务协程固定在单线程事件循环上调度。可让出执行权的任务都按单线程设计，包括耗时较长的任务。同步 MySQL 调用等会阻塞事件循环的步骤交给框架已有的分类阻塞池。

服务端回归只在 Linux 上构建 `healthykeep` 并验证受影响的业务接口。按[业务回归手册](docs/testing.md)运行 `backend/tests/run-linux-flow.py`，它用独立的 MySQL 和 Redis 实例在直连和 nginx 两个入口执行 `backend/tests/mysql-flow.mjs`。

## 应用代码约定

- 手写 C++ 遵循上游命名、Allman 大括号和格式化规范；类、成员、参数和局部变量按上游规则命名，具体以其 AGENTS.md 和开发文档为准。
- HTTP 按上游 WebServer 示例使用 `ServerManager::Register` 登记处理函数。请求体和成功响应在 `.proto` 中定义，handler 用 `GetJson` 读取请求，再调用业务方法。业务方法以最后一个输出参数填写生成的响应对象，返回 `ServiceStatus`，其中 `iCode` 为 0 表示成功，失败时给出 HTTP 状态码和 `sErrMsg`。handler 统一用 `Reply` 发送响应，由框架的 `SetJson` 序列化成功对象。
- 生成器维护的骨架、清单和协议产物按上游模块文档区分可保留的业务文件和可再生成文件；修改协议或生成规则从源头改，再生成并核对结果，不手改生成的协议和清单。每个业务模块自有并维护可保留的 CMake、源文件和依赖；`oi_module_components.cmake` 由生成器维护。仓库根 CMake 沿用上游构建入口，按生成清单遍历模块并由 `oi_add_framework_programs` 处理共用运行库；`backend/CMakeLists.txt` 仅作兼容入口。手写业务代码留在本工程，不改只读的 openidea 子模块。
- HTTP 成功响应使用既有 JSON 对象；错误使用标准 HTTP 状态码和 UTF-8 纯文本，客户端兼容旧版 JSON `error` 响应。
