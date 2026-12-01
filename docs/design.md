# HealthyKeep 工程设计

openidea 固定为只读子模块，业务代码与生成产物位于 HealthyKeep 工程。`backend/modules/protoconfig/module.proto` 驱动生成模块 main、CMake 和 HealthServer 骨架；HTTP 接入对照上游 WebServer 示例适配。每个业务模块自行维护保留的 CMake、源文件和依赖；`oi_module_components.cmake` 由生成器维护。仓库根 CMake 沿用上游构建入口，遍历生成的模块清单并由 `oi_add_framework_programs` 处理共用运行库；`backend/CMakeLists.txt` 是兼容入口。配置阶段将框架复制到 `backend/.framework`，避免生成过程写入上游子模块。

业务进程从配置文件读取监听设置，默认在本机 8766 提供 HTTP。`frontend/web` 独立提供静态资源，本地开发服务在 8765 提供页面并将 `/api/` 转发到业务进程；微信小程序是独立客户端。当前远端 Web 试用入口使用 HTTP 17011，由独立 nginx 进程提供静态文件并转发业务请求。

## 存储与身份

`backend/modules/protoconfig/db.proto` 与 `report.proto` 共同定义成员、账号、报告、指标明细、指标标准、摘要、摘要用量、识别用量及两张来源表共十张应用表，配置构建时导出 SQL 至 `backend/module/mysql_script`。账号的密码摘要、审核状态、管理员标记和会话版本存于 MySQL；业务进程使用 MySQL 8 原生驱动、`OI::Db` 连接池和事务。归档报告和指标明细使用同时支持 JSON 与数据库映射的生成对象；嵌套解析结果以 PB 存储，来源原图使用 Bytes。报告与明细的保存依赖事务。本次部署从空库重建，不迁移旧数据。

来源文件由 `source_files` 和 `report_sources` 两表管理：前者保存原件、可选 JPEG 缩略图及成员内 SHA-256 去重信息，后者记录来源引用和文件名。指标可关联来源，编辑时可按来源批量移除对应指标。

每份报告独立保存体检人性别（`male`、`female` 或 `unknown`），未提供时按 `unknown` 处理。标准的 `sexScope` 为 `all`、`male` 或 `female`，缺省为 `all`，由管理员维护。报告展示和匹配按报告性别筛选适用标准；未知性别使用通用标准，未匹配项目保留原文。模型推荐标准时同样使用适用范围过滤，性别本身不足以证明项目专属。

同一成员、同一天的指标按规范化原名合并：不存在则新增；已有字段为空时可补全；完全重复忽略。原值、单位或参考范围存在不同的非空值时整批返回 409，由用户编辑原报告修正。空名称行忽略，已命名但无值的项目可保留待补。

登录会话保存在专用 Redis 中，认证时通过 GETEX 读取并滑动续期，再核对 MySQL 账号审核状态、随机盐与会话版本；改密通过版本变化使旧会话失效，空库重建后需重新登录。Redis 连接使用配置中的 `[RedisClient]`，认证密码由 `HEALTHYKEEP_REDIS_PASSWORD` 安全注入。初始化和首次管理员授权步骤见 [README](../README.md)。

## 识别与后续验收

手工录入、照片和 PDF 是目标输入。识别采用固定输出协议，独立识别两次并逐项比较，日期和性别也参与核对，分歧需复核；性别无法确认时使用 `unknown`，用户核对草稿后才保存。业务进程通过受控转发服务调用模型，提供商密钥由转发进程管理。取消、删除、成员隔离、并发修改、识别预算、模型线路和前后端链路均须按实际运行结果验收。浏览器提取的文字仅供本人本地核对。服务端把同一份文件逐次交给模型。独立的指标趋势分析从本人已保存的报告按日期提取所选项目，使用该项的日期、原值、单位及参考范围生成建议。

## PDF 暂存与后台识别

PDF 原始字节先按成员暂存，识别请求从该成员的来源读取；断开进度连接后已启动的 PDF 任务继续执行，成功后保存关联原件的待确认表单。成员可重新登录查看、核对并确认保存，正式报告与待确认表单的归属由服务端认证身份确定。进程内任务不具备重启恢复能力。个人 DeepSeek PDF 上传供富版式解析，各轮复用文件 ID，完成或失败后尝试删除，提供商文件设置一小时到期；模型原始增量不发给浏览器。

已有数据库部署前备份，核对当前结构，按版本差异增量导入生成的 `provider_keys.sql`、`report_metrics.sql`、`source_pages.sql`、`analysis_history.sql`、`pending_imports.sql`，再执行 `backend/tools/backfill-analysis-history.sql` 回填分析历史，并检查退出码；不要重建业务库。生产入口部署静态资源及同源代理时，确认两层 nginx 的临时目录权限、请求体上限和 SSE 无缓冲；用户 nginx 可在 `http` 块启用 `gzip on; gzip_types application/javascript; gzip_min_length 1024;`，使 `.mjs` 生效。配置校验后再重载，并比较压缩传输前后解压字节。

指标的 `sourcePage` 标识来源物理页，原始 PDF 完整保留；首次按需通过 PATH 中的 `qpdf` 截取单页并写入 `source_pages` 缓存，后续复用，访问授权与原件相同。模型未给出或识别结果页码不一致时保留文件级关联；指标入口从第 1 页开始单页浏览并提示未记录来源页码，支持前后翻页。图片为第一页；可显式下载完整原件。部署时还需 PATH 中的 `prlimit`。
