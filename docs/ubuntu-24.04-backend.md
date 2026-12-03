# Ubuntu Server 24.04 后端安装手册

目标是在一台全新的 Ubuntu Server 24.04 LTS **amd64** 上部署一套可重启的 HealthyKeep。参考拓扑为单台 4 核 8 GB 主机，同机运行 MySQL 8、Redis、单线程业务服务和前端 nginx。先在回环地址完成首次管理员初始化，再按[前端构建部署手册](ubuntu-24.04-frontend.md)发布。域名审核期间停在本机验收阶段，云安全组和公网入口保持关闭。

## 执行顺序与通过条件

| 阶段 | 用什么身份执行 | 完成标志 |
| --- | --- | --- |
| 1. 准备主机与源码 | 有 sudo 权限的运维用户 | Noble amd64、源码和子模块版本明确 |
| 2. 编译及准备发布目录 | 同一用户编译，sudo 安装 | Release 二进制、随包动态库、配置、SQL 齐全 |
| 3. 初始化存储与凭据 | sudo / 本机 MySQL 管理员 | 表数与生成脚本吻合，MySQL 和 Redis 只在本机提供服务 |
| 4. 托管服务 | sudo / systemd | 服务启用，匿名档案返回 401，业务端口只监听回环 |
| 5. 引导管理员 | 运维本人 | 新账号由 pending 变为 approved 且 is_admin=1 |
| 6. 发布前端并联调 | 前端发布人员和管理员 | 同源 HTTPS、登录、手动录入及可选模型线路验收通过 |

下列 bash 段按顺序在**同一个普通用户 Bash 会话**运行，显式标注的 root 子 shell 除外。命令错误即停。新机安装只执行一次；已有实例升级走文末流程。示例把运行文件放在 `/srv/healthykeep/api`，配置和加密凭据放在 `/etc/healthykeep`。确认目录、库名、端口和服务名均由本实例独占。

## 1. 主机和源码

```bash
set -euo pipefail
. /etc/os-release
test "$ID:$VERSION_ID:$(dpkg --print-architecture)" = ubuntu:24.04:amd64
test "$(ps -p 1 -o comm= | xargs)" = systemd
test -f /sys/fs/cgroup/cgroup.controllers
sudo apt-get update
sudo apt-get install -y git ca-certificates curl openssl build-essential cmake ninja-build \
  python3 python3-cryptography python3-pymysql mysql-server mysql-client redis-server qpdf util-linux patchelf
sudo systemctl enable --now mysql redis-server
sudo systemctl is-active mysql redis-server
sudo ss -lntp
sudo mysql -NBe 'SELECT VERSION();'
redis-cli -h 127.0.0.1 -p 6379 ping
```

Ubuntu 的 `qpdf` 和 `util-linux`（提供 `/usr/bin/prlimit`）属于 PDF 运行依赖。常规录入由前端用 pdf-lib 拆页并逐页上传。旧客户端只传原件，或前端重写出的单页超过 8 MiB 时，后端在录入阶段调用这两个工具。历史缺页回填也使用它们，查看已存页直接读取数据库。完整部署保留这两个包；只编译服务无需安装。

确认 MySQL 是 8.x，Redis 回答 PONG。按 Ubuntu 专用新机的回环 MySQL 3306 和 Redis 6379 编写；检查 3306、33060（如启用）和 6379 的监听地址。若对公网监听，先修正对应服务的 bind 配置并重启。下文的 Redis 使用无密码的专用本机实例，主机上的其他本地进程也能访问它；共享主机应另配专用受认证实例，并在第 4 步注入对应的 `HEALTHYKEEP_REDIS_PASSWORD`。安装后端本身不需要开放公网端口。

```bash
SRC="$HOME/src/healthykeep"
REV=084f73ad7e41cb391eea8c36866cffe3c349900a
mkdir -p "$(dirname "$SRC")"
git clone https://github.com/orikiaru/healthykeep.git "$SRC"
cd "$SRC"
git checkout --detach "$REV"
git submodule update --init --recursive
git submodule status --recursive
test "$(git rev-parse HEAD)" = "$REV"
```

这里固定的是编写手册时的业务版本。发布其他版本时，两端一起替换为同一审核过的完整提交号。子模块状态行首应为空格。

## 2. 编译和安装发布文件

```bash
cd "$SRC"
cmake -S . -B build/service -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/service --target healthykeep --parallel 2
test -x backend/deploy/bin/healthykeep
test -s backend/module/mysql_script/process_secrets.sql
test -s backend/module/mysql_script/model_routes.sql
RELEASE="/srv/healthykeep/api/releases/$REV"
test ! -e "$RELEASE"
sudo install -d -m 0755 "$RELEASE"/{bin,lib,config,schema}
sudo install -m 0755 backend/deploy/bin/healthykeep "$RELEASE/bin/"
sudo install -m 0644 backend/.framework/cbaselib/3rd/prebuilt/linux-x64/lib/{libcrypto.so.3,libssl.so.3,libmariadb.so.3} "$RELEASE/lib/"
sudo patchelf --set-rpath '$ORIGIN/../lib' "$RELEASE/bin/healthykeep"
sudo install -m 0644 backend/deploy/config/{healthykeep.toml,indicators.json,model-prompts.json} "$RELEASE/config/"
sudo install -m 0644 backend/module/mysql_script/*.sql "$RELEASE/schema/"
# 项目默认 Redis 端口为 16379，此部署使用 Ubuntu 的 6379。
grep -qx 'port = "16379"' "$RELEASE/config/healthykeep.toml"
sudo sed -i 's/^port = "16379"$/port = "6379"/' "$RELEASE/config/healthykeep.toml"
ldd "$RELEASE/bin/healthykeep"
if ldd "$RELEASE/bin/healthykeep" | grep -q 'not found'; then exit 1; fi
sudo ln -s "releases/$REV" /srv/healthykeep/api/current
```

检查三个 SDK 库均解析至该发布目录的 lib。配置中 HealthServer 应为 127.0.0.1:8766、threadcount 为 1。4 核机器先用两个编译任务，内存不足时改为 `--parallel 1` 继续构建。服务只需要 healthykeep 目标。

## 3. 初始化空库和主机凭据

先生成系统启动所需的四份随机凭据。模型提供商 API key 在上线后的管理界面单独录入。本节使用 systemd 的主机密钥加密凭据文件；初始化时需要单独备份库外封装密钥，以及恢复加密启动凭据所需的主机材料，存入受控的独立密钥保管系统。主机和数据库的备份分别控制访问。参阅 [Ubuntu 24.04 systemd-creds 手册](https://manpages.ubuntu.com/manpages/noble/en/man1/systemd-creds.1.html)。

```bash
sudo bash <<'ROOT'
set -euo pipefail
set +x
umask 077
dir=/etc/healthykeep/credentials
install -d -m 0700 "$dir"
for name in db-password wrapping-key key-master-1 tls-proof; do
  test ! -e "$dir/$name"
done
systemd-creds setup
for name in db-password wrapping-key key-master-1 tls-proof; do
  { if [ "$name" = db-password ]; then printf 'Hk!'; fi; openssl rand -hex 32; } |
    systemd-creds encrypt --with-key=host --name="$name" - "$dir/$name"
done
ROOT
```

仅首次建库。遇到同名数据库或用户时停止并确认归属，保留已生成凭据。失败后先确认已完成到哪一行，再续做对应步骤。

```bash
sudo bash <<'ROOT'
set -euo pipefail
set +x
dbpass=$(systemd-creds decrypt /etc/healthykeep/credentials/db-password -)
mysql <<SQL
CREATE DATABASE healthykeep CHARACTER SET utf8mb4;
CREATE USER 'healthykeep'@'127.0.0.1' IDENTIFIED BY '${dbpass}';
GRANT SELECT, INSERT, UPDATE, DELETE ON healthykeep.* TO 'healthykeep'@'127.0.0.1';
SQL
unset dbpass
ROOT
for schema in "$RELEASE"/schema/*.sql; do
  sudo mysql --database=healthykeep < "$schema"
done
expected=$(find "$RELEASE/schema" -maxdepth 1 -name '*.sql' | wc -l)
actual=$(sudo mysql -NBe "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema='healthykeep' AND table_type='BASE TABLE'")
test "$expected" -eq "$actual"
```

SQL 由配置阶段生成。只导入业务目录顶层的表，每张表的建表和校验由部署管理员执行，运行账号只持有业务 DML 权限。

## 4. 交给 systemd 管理

```bash
getent passwd healthykeep >/dev/null || sudo useradd --system --user-group --home-dir /var/lib/healthykeep --shell /usr/sbin/nologin healthykeep
sudo install -d -m 0755 /usr/local/libexec/healthykeep
sudo tee /usr/local/libexec/healthykeep/start >/dev/null <<'SH'
#!/bin/sh
set -eu
set +x
HEALTHYKEEP_MYSQL_PASSWORD=$(cat "$CREDENTIALS_DIRECTORY/db-password")
HEALTHYKEEP_PROCESS_WRAPPING_KEY=$(cat "$CREDENTIALS_DIRECTORY/wrapping-key")
HEALTHYKEEP_KEY_MASTER_1=$(cat "$CREDENTIALS_DIRECTORY/key-master-1")
HEALTHYKEEP_TLS_PROXY_TOKEN=$(cat "$CREDENTIALS_DIRECTORY/tls-proof")
if [ -f "$CREDENTIALS_DIRECTORY/redis-password" ]; then
  HEALTHYKEEP_REDIS_PASSWORD=$(cat "$CREDENTIALS_DIRECTORY/redis-password")
  export HEALTHYKEEP_REDIS_PASSWORD
fi
export HEALTHYKEEP_MYSQL_PASSWORD HEALTHYKEEP_PROCESS_WRAPPING_KEY HEALTHYKEEP_KEY_MASTER_1 HEALTHYKEEP_TLS_PROXY_TOKEN
exec /srv/healthykeep/api/current/bin/healthykeep --config /srv/healthykeep/api/current/config/healthykeep.toml
SH
sudo chmod 0755 /usr/local/libexec/healthykeep/start
sudo tee /etc/systemd/system/healthykeep.service >/dev/null <<'UNIT'
[Unit]
Description=HealthyKeep archive API
After=network.target mysql.service redis-server.service
Requires=mysql.service redis-server.service

[Service]
Type=simple
User=healthykeep
Group=healthykeep
StateDirectory=healthykeep
WorkingDirectory=/var/lib/healthykeep
UMask=0077
Environment=HEALTHYKEEP_MYSQL_HOST=127.0.0.1 HEALTHYKEEP_MYSQL_PORT=3306 HEALTHYKEEP_MYSQL_DATABASE=healthykeep HEALTHYKEEP_MYSQL_USER=healthykeep
Environment=HEALTHYKEEP_RULES=/srv/healthykeep/api/current/config/indicators.json HEALTHYKEEP_PROMPTS=/srv/healthykeep/api/current/config/model-prompts.json
LoadCredentialEncrypted=db-password:/etc/healthykeep/credentials/db-password
LoadCredentialEncrypted=wrapping-key:/etc/healthykeep/credentials/wrapping-key
LoadCredentialEncrypted=key-master-1:/etc/healthykeep/credentials/key-master-1
LoadCredentialEncrypted=tls-proof:/etc/healthykeep/credentials/tls-proof
ExecStart=/usr/local/libexec/healthykeep/start
Restart=on-failure
RestartSec=3
LimitCORE=0
MemorySwapMax=0
NoNewPrivileges=true
PrivateTmp=true
ProtectSystem=strict
ProtectHome=true

[Install]
WantedBy=multi-user.target
UNIT
sudo systemd-analyze verify /etc/systemd/system/healthykeep.service
```

**仅当 Redis 已启用密码认证**，首次启动前执行下面这段，为服务提供现有 Redis 密码。这里使用默认 Redis 用户；通过隐藏输入传给加密工具。已有库的 redis-auth 记录优先，重设 Redis 口令须同步安排凭据轮换。

```bash
sudo -v
sudo test ! -e /etc/healthykeep/credentials/redis-password
systemd-ask-password '输入本实例的 Redis 密码' | sudo systemd-creds encrypt --with-key=host --name=redis-password - /etc/healthykeep/credentials/redis-password
sudo install -d /etc/systemd/system/healthykeep.service.d
sudo tee /etc/systemd/system/healthykeep.service.d/redis.conf >/dev/null <<'UNIT'
[Service]
LoadCredentialEncrypted=redis-password:/etc/healthykeep/credentials/redis-password
UNIT
```

两种 Redis 配置均从这里继续启动。

```bash
sudo systemctl daemon-reload
sudo systemctl enable --now healthykeep
sudo systemctl is-active healthykeep
cg=$(systemctl show --property=ControlGroup --value healthykeep)
test "$(cat "/sys/fs/cgroup$cg/memory.swap.max")" = 0
sudo ss -lntp 'sport = :8766'
test "$(curl -sS --retry 5 --retry-connrefused -o /dev/null -w '%{http_code}' http://127.0.0.1:8766/api/archive)" = 401
```

业务保持在回环监听。若返回 502 或连接失败，先在本机检查 `systemctl status healthykeep --no-pager`、最近的 `journalctl -u healthykeep`、动态库和配置文件权限。只在机器上查看必要的状态和错误类别。模型凭据通过 HTTPS 密码输入框提交，不写入此启动脚本、unit 或 nginx。

## 5. 在开放注册之前建立首位管理员

在业务主机本地运行下面命令，用隐藏输入创建运维本人控制的账号。先完成注册再授予管理员，防止把已有同名账号误设为管理员。首位管理员用户名在此步骤限定为 ASCII 字母开头、3–40 位字母数字或下划线，便于安全传给下面的 SQL。

```bash
read -rp '首次管理员用户名: ' HK_ADMIN
[[ "$HK_ADMIN" =~ ^[A-Za-z][A-Za-z0-9_]{2,39}$ ]]
python3 - "$HK_ADMIN" <<'PY'
import getpass, json, sys, urllib.request
password = getpass.getpass("新管理员密码: ")
if password != getpass.getpass("确认密码: "):
    raise SystemExit("两次密码不一致")
request = urllib.request.Request("http://127.0.0.1:8766/api/auth/register",
    data=json.dumps({"username": sys.argv[1], "password": password}).encode(),
    headers={"Content-Type": "application/json"})
with urllib.request.urlopen(request, timeout=10) as response:
    if json.load(response).get("status") != "pending":
        raise SystemExit("未确认新注册账号，停止授权")
PY
rows=$(sudo mysql --database=healthykeep -NB <<SQL
UPDATE accounts a JOIN members m ON m.id=a.member_id
SET a.status='approved', a.is_admin=1
WHERE m.name='$HK_ADMIN' AND a.status='pending' AND a.is_admin=0;
SELECT ROW_COUNT();
SQL
)
test "$rows" = 1
sudo mysql healthykeep -NBe "SELECT a.status,a.is_admin FROM accounts a JOIN members m ON m.id=a.member_id WHERE m.name='$HK_ADMIN'"
```

预期恰好一行 `approved  1`。密码长度为 8 至 128 个 UTF-8 字节。若注册提示重名，先核实账号归属。前端 HTTPS 上线后用这个账户实际登录，打开「账号审核」。普通新用户保持待审核；审核时可授予仅档案服务和个人模型，或连同公共模型额度一起批准。

## 6. 接入同源 HTTPS 并验收

以下命令为前端 nginx 生成本机专用的代理身份头，值与后端加载的 tls-proof 一致。该值只证明 TLS 代理身份。目录可先行准备，实际开放站点由前端发布步骤控制。

```bash
sudo bash <<'ROOT'
set -euo pipefail
set +x
umask 077
dir=/etc/nginx/snippets
install -d "$dir"
file="$dir/healthykeep-proof.conf"
test ! -e "$file"
proof=$(systemd-creds decrypt /etc/healthykeep/credentials/tls-proof -)
[[ "$proof" =~ ^[0-9a-f]{64}$ ]]
printf 'proxy_set_header X-HealthyKeep-Tls "%s";\n' "$proof" > "$file"
chmod 0600 "$file"
ROOT
```

转到[前端手册](ubuntu-24.04-frontend.md)编译并发布。用合成数据走一遍「登录 → 手动录入 → 重新打开档案」，并检查普通账号看不到管理入口。需要 AI 时，管理员在「模型线路」确认可信 HTTPS 端点、模型及照片/PDF 能力，再在「公共模型密钥」录入；成员在「个人模型密钥」录入自己的凭据。用虚构 PDF 验证识别、进度、核对和保存。真实线路测试会产生调用费用，可先只执行隔离回归。

内置 GPT 的公共线路还需指定上游支持的模型。若使用此线路，通过 `sudo systemctl edit healthykeep` 写入以下 drop-in，将占位模型替换为账号实际可用的模型。仅当上游兼容该接口的文件输入时才启用文档能力。保存后运行 `sudo systemctl daemon-reload` 和 `sudo systemctl restart healthykeep`，重新检查 401 和管理界面的线路状态。

```ini
[Service]
Environment=HEALTHYKEEP_GPT_MODEL=replace-with-available-model
Environment=HEALTHYKEEP_GPT_DOCUMENTS=1
```

**发布记录**保留前后端提交号、子模块提交号、Node 版本、应用服务状态、入口检查和测试结果。不要记录账号密码、请求头、模型凭据或真实报告。

## 回归、升级和恢复

- **业务回归**。先按前端手册安装 Node，将 node 和 /usr/sbin 加入普通测试用户 PATH。在可运行独立 mysqld 的隔离 Ubuntu 构建机，用同版源码执行 `HK_TEST_ROTATE=1 python3 backend/tests/run-linux-flow.py`，须安装 nginx 测试程序。通过标志是 `PASS: direct HTTP, nginx, Redis expiry and upload limits. Test services stopped.` 及退出码零。Ubuntu 的 mysqld AppArmor 策略可能限制临时数据目录，应为隔离测试实例配置适当策略；生产服务保持原有安全策略。详见[业务回归手册](testing.md)。
- **升级**。先记录当前发布链接，停止业务写入并完成受控 MySQL 备份，包含原件和密文；验证可恢复，并独立保管库外密钥。用新提交重复第 2 步至链接切换前，将配置中的端口等本机差异核对到新版。按版本差异增量导入生成 SQL 和所需离线回填工具；不要对已有库走空库步骤。数据库变更详见[项目说明](../README.md)。确认新版本目录完整后切换链接并重启。
- **应用回滚**。使用下面同一个切换流程，把目标设为上一个兼容发布目录。若数据结构已不兼容，保持停写，在独立库验证备份恢复及密钥可解密后再切换连接。应用回滚和数据恢复分别决策。

```bash
readlink -f /srv/healthykeep/api/current
read -rp '已审核的目标版本完整 Git SHA: ' target
[[ "$target" =~ ^[a-f0-9]{40}$ ]]
test -x "/srv/healthykeep/api/releases/$target/bin/healthykeep"
sudo ln -s "releases/$target" /srv/healthykeep/api/current.next
sudo mv -Tf /srv/healthykeep/api/current.next /srv/healthykeep/api/current
sudo systemctl restart healthykeep
test "$(curl -sS --retry 5 --retry-connrefused -o /dev/null -w '%{http_code}' http://127.0.0.1:8766/api/archive)" = 401
```

发布检查失败时保留上一个可用目录，检查目标版本配置及迁移状态再处理。停应用可执行 `sudo systemctl stop healthykeep`；对外入口的启停按前端手册单独操作。
