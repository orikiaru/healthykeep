# HealthyKeep 项目指令

开始本项目任务时，完整读取并遵循 [openidea 的 AGENTS.md](vendor/openidea/AGENTS.md)。其中的文档、规则索引、示例和工具路径均相对于 `vendor/openidea/` 解析。

同时枚举 [上游技能目录](vendor/openidea/.agents/skills/) 下全部 `*/SKILL.md`，读取每项技能的说明，按原文的触发条件使用。以当前子模块版本为准。

openidea 是只读依赖。业务模块的设计、生成和接入遵循上游 AGENTS.md 指向的开发文档与 module 示例，应用代码和生成产物放在 HealthyKeep 工程内。

## 应用代码约定

- 手写 C++ 遵循上游命名、Allman 大括号和格式化规范；类、成员、参数和局部变量按上游规则命名，具体以其 AGENTS.md 和开发文档为准。
- HTTP 按上游 WebServer 示例使用 `ServerManager::Register` 登记处理函数，包含 `oi_http_json.h` 并使用请求 `GetJson`、回复 `SetJson`。应用边界以 `.proto` 定义并生成的 rpcdata 对象传递，按需补充业务校验。
- 生成器维护的骨架、清单和协议产物按上游模块文档区分可保留的业务文件和可再生成文件；修改协议或生成规则从源头改，再生成并核对结果，不手改生成的协议和清单。每个业务模块自有并维护可保留的 CMake、源文件和依赖；`oi_module_components.cmake` 由生成器维护。仓库根 CMake 沿用上游构建入口，按生成清单遍历模块并由 `oi_add_framework_programs` 处理共用运行库；`backend/CMakeLists.txt` 仅作兼容入口。手写业务代码留在本工程，不改只读的 openidea 子模块。
- HTTP 成功响应使用既有 JSON 对象；错误使用标准 HTTP 状态码和 UTF-8 纯文本，客户端兼容旧版 JSON `error` 响应。
