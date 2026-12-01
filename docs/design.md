# HealthyKeep 工程设计

openidea 固定为只读子模块，业务代码与生成产物位于 HealthyKeep 工程。`backend/modules/protoconfig/module.proto` 驱动生成模块 main、CMake 和 HealthServer 骨架；HTTP 接入对照上游 WebServer 示例适配。每个业务模块自行维护保留的 CMake、源文件和依赖；`oi_module_components.cmake` 由生成器维护。仓库根 CMake 沿用上游构建入口，遍历生成的模块清单并由 `oi_add_framework_programs` 处理共用运行库；`backend/CMakeLists.txt` 是兼容入口。配置阶段将框架复制到 `backend/.framework`，避免生成过程写入上游子模块。

业务进程从配置文件读取监听设置，默认在本机 8766 提供 HTTP。`frontend/web` 独立提供静态资源，本地开发服务在 8765 提供页面并将 `/api/` 转发到业务进程；微信小程序是独立客户端。正式部署由 HTTPS 入口提供静态资源并转发业务请求。

## 存储与身份

`backend/modules/protoconfig/db.proto` 定义成员、报告、指标明细、摘要、摘要用量和识别用量六张应用表，配置构建时导出 SQL 至 `backend/module/mysql_script`。业务进程使用 MySQL 8 原生驱动、`OI::Db` 连接池和事务；初始化步骤及环境变量见 [README](../README.md)。报告与明细的保存依赖事务，成员访问码以 SHA-256 小写十六进制摘要存储。旧 SQLite 数据不会自动迁移，迁移前需保留原库并核对归属、行数及原值。

## 识别与后续验收

手工录入、照片和 PDF 是目标输入。识别采用固定输出协议，独立识别两次并逐项比较，分歧需复核；用户确认后才保存。业务进程通过受控转发服务调用模型，提供商密钥由转发进程管理。取消、删除、成员隔离、并发修改、识别预算、模型线路和前后端链路均须按实际运行结果验收。OCR 共同错误不能仅靠两次模型输出一致排除，应保留原件供本人核对。
