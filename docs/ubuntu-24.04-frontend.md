# Ubuntu 24.04 前端构建与部署

本手册面向 Ubuntu 24.04 amd64，从源码构建同源 HTTPS Web 入口，并说明微信和 App 的发布边界。后端应先按 [Ubuntu 后端部署手册](ubuntu-24.04-backend.md)完成部署，业务进程仅供本机可信 nginx 访问，默认地址 `127.0.0.1:8766`。以下命令使用 Bash。独立构建时可在另一台 Ubuntu amd64 机器执行构建步骤，将完整 dist 目录交给 nginx 主机发布。域名和证书路径按部署环境填写。不要把模型 API key 写入命令、配置或日志。

## 准备环境

```bash
. /etc/os-release
printf '%s %s\n' "$PRETTY_NAME" "$(dpkg --print-architecture)"
sudo apt update
sudo apt install -y ca-certificates curl git xz-utils openssl
```

确认系统为 Ubuntu 24.04、架构为 `amd64`。审核期间关闭公网 80、443 入站，并核对现有服务和云防火墙；先不安装或启动 nginx。以下以 Node.js 22.23.5 为可复现基线，版本达到项目要求，但升级 Node 时应重新核对版本和摘要，更新后重新构建验证。下载目录由当前用户独占，校验值来自 [Node.js 官方该版本清单](https://nodejs.org/dist/v22.23.5/SHASUMS256.txt)。

```bash
set -e
NODE_TMP=$(mktemp -d)
chmod 700 "$NODE_TMP"
curl -fsSL https://nodejs.org/dist/v22.23.5/node-v22.23.5-linux-x64.tar.xz -o "$NODE_TMP/node.tar.xz"
printf '%s  %s\n' cdeb8670a0c81f51b4dc4ac61919f9b1ad917b304bf8221eb939570663d240f8 "$NODE_TMP/node.tar.xz" | sha256sum -c -
sudo install -d /opt/healthykeep/node
sudo tar -xJf "$NODE_TMP/node.tar.xz" -C /opt/healthykeep/node --strip-components=1
rm -rf "$NODE_TMP"
export PATH="/opt/healthykeep/node/bin:/usr/sbin:$PATH"
node --version
npm --version
```

确保目标 Node 目录为空或为本次专用目录，避免混入旧版本。后续每个构建 shell 均须设置上述 `PATH`。后端手册已检出的源码可直接复用；独立从零获取时使用下面的固定提交：

```bash
mkdir -p "$HOME/src"
git clone --recurse-submodules https://github.com/orikiaru/healthykeep.git "$HOME/src/healthykeep"
cd "$HOME/src/healthykeep"
git checkout --detach 084f73ad7e41cb391eea8c36866cffe3c349900a
git submodule update --init --recursive
git rev-parse HEAD
node --version
npm --version
```

目录已存在时不要再次 clone：先检查其工作区和版本，确认后进入 `cd "$HOME/src/healthykeep"`。本手册以提交 `084f73ad7e41cb391eea8c36866cffe3c349900a` 为基线；升级时以审核后的目标提交及其锁文件为准。

## 构建 Web

在仓库根目录执行，两个目录各有锁文件，均用 `npm ci` 安装：

```bash
npm --prefix frontend/client ci
npm --prefix frontend/web ci
unset VITE_API_BASE_URL
npm --prefix frontend/web run build
test -f frontend/web/dist/index.html
test -f frontend/web/dist/mobile/index.html
test -f frontend/web/dist/desktop.html
```

构建入口先编译共享 H5，再将其与桌面增强工具合并到 `frontend/web/dist`。`/` 和 `/mobile/` 是同一移动页面，`/desktop.html` 是桌面增强工具。默认请求同源 `/api/`，适合下述配置；不要把开发服务或 Vite 预览当作生产服务。如 API 与网页分机，优先由前端 nginx 同源转发，在后端网络侧仅放行可信代理。若确有跨域部署需求，可用 `npm --prefix frontend/web run build -- --api-base-url=https://archive.example.invalid` 指定实际 HTTPS 源，并由 API 侧正确配置跨域；该地址会进入构建产物，不应含凭据。

## nginx 安装和回环预验收

Ubuntu 的 nginx 包可能在安装时自动启动默认站点并监听公网 80。审核期继续保持网络入站关闭，仅在明确允许安装以进行本地验收后，安装前先屏蔽服务自动启动，然后检查实际监听情况。已有 nginx 的机器先核对其现有站点和使用者，不要直接屏蔽正在使用的服务。

```bash
sudo systemctl mask nginx.service
sudo apt install -y nginx
sudo systemctl is-active nginx || true
sudo ss -lntp
```

下例为独立、临时的仅回环 HTTPS 验收，不能作为公网证书。先按后端手册启动本机后端。临时代理清空 TLS 证明头，用于静态页面与匿名 API 验收；录入模型密钥在正式可信 TLS 入口验收。下面生成临时自签名证书，启动只监听 `127.0.0.1:18443` 的独立 nginx，使用该证书作为本次客户端信任锚；脚本只接受 URL，没有 `--cacert` 参数，因此 Node 用 `NODE_EXTRA_CA_CERTS` 显式信任该证书。脚本从仓库的 `frontend/web/dist` 读期望文件，必须使用刚构建的版本。

```bash
cd "$HOME/src/healthykeep"
HK_PREVIEW=$(mktemp -d)
chmod 700 "$HK_PREVIEW"
openssl req -x509 -newkey rsa:2048 -nodes -days 1 -keyout "$HK_PREVIEW/key.pem" -out "$HK_PREVIEW/cert.pem" -subj '/CN=127.0.0.1' -addext 'subjectAltName=IP:127.0.0.1'
mkdir "$HK_PREVIEW"/{client,proxy,fastcgi,uwsgi,scgi}
cat > "$HK_PREVIEW/nginx.conf" <<EOF
error_log stderr;
worker_processes 1;
pid $HK_PREVIEW/nginx.pid;
events { worker_connections 128; }
http {
    include /etc/nginx/mime.types;
    access_log off;
    client_body_temp_path $HK_PREVIEW/client;
    proxy_temp_path $HK_PREVIEW/proxy;
    fastcgi_temp_path $HK_PREVIEW/fastcgi;
    uwsgi_temp_path $HK_PREVIEW/uwsgi;
    scgi_temp_path $HK_PREVIEW/scgi;
    server {
        listen 127.0.0.1:18443 ssl;
        ssl_certificate $HK_PREVIEW/cert.pem;
        ssl_certificate_key $HK_PREVIEW/key.pem;
        root $HOME/src/healthykeep/frontend/web/dist;
        index index.html;
        location /api/ {
            proxy_set_header X-HealthyKeep-Tls "";
            proxy_pass http://127.0.0.1:8766;
            proxy_http_version 1.1;
            proxy_read_timeout 360s;
            proxy_buffering off;
            client_max_body_size 9m;
        }
        location ~ \.mjs\$ { default_type application/javascript; try_files \$uri =404; }
        location ~ \.wasm\$ { default_type application/wasm; try_files \$uri =404; }
        location / { try_files \$uri \$uri/ =404; }
    }
}
EOF
nginx -p "$HK_PREVIEW/" -e stderr -t -c "$HK_PREVIEW/nginx.conf"
nginx -p "$HK_PREVIEW/" -e stderr -c "$HK_PREVIEW/nginx.conf"
curl --cacert "$HK_PREVIEW/cert.pem" -fsS https://127.0.0.1:18443/ -o /dev/null
NODE_EXTRA_CA_CERTS="$HK_PREVIEW/cert.pem" node frontend/web/tests/deployment-smoke.mjs https://127.0.0.1:18443/
nginx -p "$HK_PREVIEW/" -e stderr -s quit -c "$HK_PREVIEW/nginx.conf"
rm -rf "$HK_PREVIEW"
```

若检查失败，仍需执行最后两行停止临时 nginx 并清理；先确认端口未被其他进程使用。临时 nginx 的主进程和工作进程都以当前普通用户运行，目录权限仅供本机验收；不要开放 18443 到外网。回环通过不代表公网、真实证书或真机通过。

## 公网发布与 nginx

仅在允许上线后开放公网入口。先准备域名、有效证书和私钥，并按后端手册配置 `/etc/nginx/snippets/healthykeep-proof.conf`，其代理证明须与后端一致，权限受限；不要在本文或仓库中写入其值。以下示例中将 `archive.example.invalid` 和证书路径替换为真实值，避免与其他默认站点的监听或域名冲突。已有生产站点应合并对应配置，避免重复创建虚拟主机。HTTPS 代理必须覆盖客户端同名证明头，包含文件须提供相应 `proxy_set_header X-HealthyKeep-Tls` 指令。HTTP 如提供重定向，不应代理 API。

证书可由运营商或 CA 下发：将证书链和私钥分别安装到下例路径并限制私钥权限，确认域名匹配、证书链有效及续期责任。也可自行申请：在域名已指向本机、允许临时开放 80 供 ACME 验证且没有其他程序占用 80 的条件下，执行 `sudo apt install -y certbot` 安装后，执行 `sudo certbot certonly --standalone -d 实际域名`，按提示完成联系信息和协议确认，再检查 `/etc/letsencrypt/live/实际域名/` 中的证书及续期；如不能开放 80，使用 CA 支持的 DNS 验证方式。证书与私钥不要提交仓库。

为每次构建创建独立版本目录，将静态根原子切换到新版本：

```bash
RELEASE="$(date -u +%Y%m%dT%H%M%SZ)-$(git rev-parse --short=12 HEAD)"
sudo install -d /srv/healthykeep/www/releases
sudo mkdir "/srv/healthykeep/www/releases/$RELEASE"
sudo cp -a frontend/web/dist/. "/srv/healthykeep/www/releases/$RELEASE/"
sudo chmod -R a+rX "/srv/healthykeep/www/releases/$RELEASE"
sudo ln -s "releases/$RELEASE" /srv/healthykeep/www/current.next
sudo mv -Tf /srv/healthykeep/www/current.next /srv/healthykeep/www/current
```

如果 `current.next` 已存在，先检查是否有其他部署正在进行，不要覆盖。保留旧版本目录以便回滚。以下为 `/etc/nginx/sites-available/healthykeep` 的完整示例：

```nginx
server {
    listen 80;
    server_name archive.example.invalid;
    return 301 https://$host$request_uri;
}
server {
    listen 443 ssl;
    server_name archive.example.invalid;
    ssl_certificate /etc/letsencrypt/live/archive.example.invalid/fullchain.pem;
    ssl_certificate_key /etc/letsencrypt/live/archive.example.invalid/privkey.pem;
    root /srv/healthykeep/www/current;
    index index.html;
    location /api/ {
        include /etc/nginx/snippets/healthykeep-proof.conf;
        proxy_pass http://127.0.0.1:8766;
        proxy_http_version 1.1;
        proxy_read_timeout 360s;
        proxy_buffering off;
        client_max_body_size 9m;
    }
    location ~ \.mjs$ { default_type application/javascript; try_files $uri =404; }
    location ~ \.wasm$ { default_type application/wasm; try_files $uri =404; }
    location / { try_files $uri $uri/ =404; }
}
```

请求体上限为 9 MiB，给 8 MiB 原件及 multipart 字段留出空间；SSE 需要关闭代理缓冲。确保 nginx 可读取静态文件、证书并能访问其请求体临时目录。启用配置前确认站点与证书均已准备：

```bash
sudo ln -s /etc/nginx/sites-available/healthykeep /etc/nginx/sites-enabled/healthykeep
sudo nginx -t
sudo systemctl unmask nginx.service
sudo systemctl enable --now nginx
sudo systemctl reload nginx
```

启用前检查 sites-enabled 中的站点，禁用与本域名或端口冲突的默认站点，确认云防火墙和主机防火墙仅按上线计划开放端口。`nginx -t` 失败时先修正，切勿重载；修改已有配置前保存可恢复的副本。配置中的代理证明由可信 HTTPS 入口注入，后端不应向公网开放。

## 验证、升级与回滚

在同一源码目录和本次构建产物仍存在时运行只读冒烟检查，替换为真实 HTTPS 根地址：

```bash
node frontend/web/tests/deployment-smoke.mjs https://archive.example.invalid/
```

脚本比较三个入口及其引用的资源与本次构建字节，并检查匿名档案返回 401。还应在浏览器用测试账号检查登录、上传和流式进度，避免使用真实报告和密钥作为测试数据；证书应受设备信任。发布后发生错误时检查 nginx 配置、服务状态和后端日志，日志不得包含凭据或档案内容。

升级时先记录当前链接目标，再切换源码至审核版本、更新子模块、以锁文件重新安装并构建；按上节创建新目录并切换，重新执行冒烟及业务检查。涉及后端或数据库变更时先按后端手册备份、升级并确认前后端兼容，不能仅回滚静态文件就假定数据已回滚。

回滚前确认旧版本仍与当前后端兼容；将下例中的版本目录替换为此前记录的实际目录名：

```bash
readlink /srv/healthykeep/www/current
OLD_RELEASE=替换为已确认的旧版本目录名
test -d "/srv/healthykeep/www/releases/$OLD_RELEASE"
sudo ln -s "releases/$OLD_RELEASE" /srv/healthykeep/www/current.next
sudo mv -Tf /srv/healthykeep/www/current.next /srv/healthykeep/www/current
```

静态文件切换无需重载 nginx。使用旧版本对应的构建产物重新运行冒烟脚本并检查关键业务；若同时回滚 nginx 配置，先 `sudo nginx -t` 再重载。保留足够的历史发布目录及对应源码版本。

## 微信小程序和 App

设备包必须内置设备能访问且证书有效的 HTTPS 服务源。以下 `.invalid` 域名是占位值，实际发布前替换；地址只能是 HTTPS 源，可带端口，不能包含路径或凭据。

```bash
npm --prefix frontend/client run build:mp-weixin -- --api-base-url=https://archive.example.invalid
npm --prefix frontend/client run build:app -- --api-base-url=https://archive.example.invalid
```

微信产物位于 `frontend/wechat/miniapp/generated/`。首次构建仅在本机配置不存在时从游客模板初始化；使用微信开发者工具导入 `frontend/wechat`，在本机配置真实 AppID，并在微信后台登记合法请求及下载域名。项目配置属于本机文件，不能提交。开发者工具编译、预览、真机检查并按微信平台流程上传审核发布；Ubuntu 构建成功不等于平台审核或真机通过。

App 产物位于 `frontend/client/dist/build/app`，是 uni-app App 资源，并非已签名的 Android 或 iOS 安装包。后续使用适用的 uni-app 原生打包环境、平台 SDK 和独立保管的签名材料完成打包、安装和平台发布；iOS 还需相应的 Apple 构建与签名环境。现有 Capacitor 配置是历史壳工程，不代表上述命令已生成原生安装包。设备上应以虚构数据检查登录、网络、文件选择、相机及预览，签名安装和真机验收需另行记录。更多测试范围见 [业务回归手册](testing.md)。
