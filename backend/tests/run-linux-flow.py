"""Run the HealthyKeep HTTP regression against disposable Linux services."""

from contextlib import ExitStack, closing, contextmanager
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import hashlib
import hmac
import os
import secrets
import shutil
import socket
import subprocess
import time
import urllib.request

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import AESGCM


ROOT = Path(__file__).resolve().parents[2]
CONFIG = ROOT / "backend/deploy/config"
HOST = "127.0.0.1"


def test_ports(count):
    with ExitStack() as stack:
        sockets = [stack.enter_context(socket.socket()) for _ in range(count)]
        for sock in sockets:
            sock.bind((HOST, 0))
        return [sock.getsockname()[1] for sock in sockets]


@contextmanager
def service(name, args, port, work, env=None):
    with (work / (name + ".log")).open("w") as log:
        process = subprocess.Popen(args, cwd=work, env=env, stdout=log, stderr=log)
        try:
            deadline = time.monotonic() + 30
            while process.poll() is None and time.monotonic() < deadline:
                try:
                    with socket.create_connection((HOST, port), timeout=0.2):
                        break
                except OSError:
                    time.sleep(0.1)
            else:
                raise RuntimeError(f"{name} did not start on port {port} (exit {process.poll()})")
            yield
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def check_flow(label, port, env, fixture, gateway_key, ttl=False):
    # Check the server's declared-size limit before sending a request body.
    with socket.create_connection((HOST, port), timeout=5) as sock:
        sock.sendall(b"POST /api/import/draft?provider=GPT&consent=true HTTP/1.1\r\n"
                     b"Host: localhost\r\nConnection: close\r\nContent-Type: application/pdf\r\n"
                     b"Content-Length: 8388609\r\n\r\n")
        with sock.makefile("rb") as response:
            status = response.readline().split()
        if status[1:2] != [b"413"]:
            raise RuntimeError(f"{label}: expected 413, received {status[:2]}")
    options = dict(env, TEST_HTTP_PORT=str(port))
    if ttl:
        options["TEST_AUTH_TTL_SECONDS"] = env["HEALTHYKEEP_SESSION_TTL_SECONDS"]
    print(f"Running {label}", flush=True)
    subprocess.run(["node", ROOT / "backend/tests/mysql-flow.mjs", fixture],
                   env=options, input=gateway_key, text=True, check=True, timeout=300)


def run(work, stack, binary):
    mysql_port, redis_port, api_port, relay_port, proxy_port, tls_port, personal_port, byok_api, byok_tls = test_ports(9)
    datadir = work / "mysql"
    datadir.mkdir()
    root_password = secrets.token_hex(24)
    db_password = secrets.token_hex(24)
    init = work / "init.sql"
    init.write_text(f"ALTER USER 'root'@'localhost' IDENTIFIED BY '{root_password}';\n")
    client = work / "client.cnf"
    client.write_text(f"[client]\nuser=root\npassword={root_password}\n")
    with (work / "mysql-init.log").open("w") as log:
        subprocess.run(["mysqld", "--no-defaults", "--initialize-insecure", f"--datadir={datadir}"],
                       check=True, stdout=log, stderr=log)
    mysql_socket = work / "my.sock"
    stack.enter_context(service("mysqld", ["mysqld", "--no-defaults", f"--datadir={datadir}",
        f"--socket={mysql_socket}", f"--pid-file={work}/my.pid", f"--bind-address={HOST}",
        f"--port={mysql_port}", f"--init-file={init}", "--mysqlx=OFF", "--skip-log-bin",
        "--secure-file-priv=NULL"], mysql_port, work))

    def sql(statement, database=None):
        cmd = ["mysql", f"--defaults-file={client}", "--protocol=socket", f"--socket={mysql_socket}",
               "--batch", "--skip-column-names", "--default-character-set=utf8mb4"]
        if database:
            cmd.append(database)
        return subprocess.run(cmd, input=statement, text=True, stdout=subprocess.PIPE, check=True).stdout.strip()

    if Path(sql("SELECT @@datadir")).resolve() != datadir:
        raise RuntimeError("MySQL is not using the temporary data directory")
    database = "hk_regression"
    sql(f"CREATE DATABASE {database} CHARACTER SET utf8mb4; "
        f"CREATE USER 'hk_test'@'{HOST}' IDENTIFIED BY '{db_password}'; "
        f"GRANT ALL ON {database}.* TO 'hk_test'@'{HOST}';")
    for table in sorted((ROOT / "backend/module/mysql_script").glob("*.sql")):
        sql(table.read_text(), database)
    stack.enter_context(service("redis", ["redis-server", "--bind", HOST, "--port", str(redis_port),
        "--dir", str(work), "--save", "", "--appendonly", "no"], redis_port, work))
    config = (CONFIG / "healthykeep.toml").read_text()
    if config.count('port = "16379"') != 1 or config.count("port = 8766") != 1:
        raise RuntimeError("Cannot locate the Redis and HTTP ports in healthykeep.toml")
    config = config.replace('port = "16379"', f'port = "{redis_port}"').replace("port = 8766", f"port = {api_port}")
    app_config = work / "healthykeep.toml"
    app_config.write_text(config)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("HEALTHYKEEP_", "TEST_"))}
    env.update(HEALTHYKEEP_MYSQL_HOST=HOST, HEALTHYKEEP_MYSQL_PORT=str(mysql_port),
               HEALTHYKEEP_MYSQL_DATABASE=database, HEALTHYKEEP_MYSQL_USER="hk_test",
               HEALTHYKEEP_MYSQL_PASSWORD=db_password, HEALTHYKEEP_SESSION_TTL_SECONDS="20",
               TEST_RELAY_PORT=str(relay_port),
               HEALTHYKEEP_DEEPSEEK_FILE_RELAY="1",
               HEALTHYKEEP_GPT_MODEL="fixture-multimodal", HEALTHYKEEP_GPT_DOCUMENTS="1",
               HEALTHYKEEP_RULES=str(CONFIG / "indicators.json"), HEALTHYKEEP_PROMPTS=str(CONFIG / "model-prompts.json"))
    cert, key = work / "fixture.crt", work / "fixture.key"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                    "-keyout", key, "-out", cert, "-subj", "/CN=localhost",
                    "-addext", "subjectAltName=DNS:localhost,IP:127.0.0.1"], check=True, stderr=subprocess.DEVNULL)
    routes = work / "routes.json"
    routes.write_text(json.dumps({"routes": [{"id": name, "platformUrl": f"https://localhost:{personal_port}/{name}/platform",
        "platformModel": f"{name}-platform", "personalUrl": f"https://localhost:{personal_port}/{name}/personal",
        "personalModel": f"{name}-personal", "documents": True} for name in ("RouteA", "RouteB")]}))
    env.update(HEALTHYKEEP_PROCESS_WRAPPING_KEY=secrets.token_hex(32), HEALTHYKEEP_KEY_MASTER_1=secrets.token_hex(32), HEALTHYKEEP_KEY_MASTER_2=secrets.token_hex(32),
               HEALTHYKEEP_MODEL_ROUTES=str(routes),
               TEST_MYSQL_DEFAULTS=str(client), TEST_MYSQL_SOCKET=str(mysql_socket), HEALTHYKEEP_TLS_PROXY_TOKEN=secrets.token_hex(32),
               HEALTHYKEEP_PERSONAL_CA=str(cert), TEST_TLS_KEY=str(key), NODE_EXTRA_CA_CERTS=str(cert),
               HEALTHYKEEP_PLATFORM_DEEPSEEK_URL=f"https://localhost:{relay_port}/v1/chat/completions",
               HEALTHYKEEP_PLATFORM_GPT_URL=f"https://localhost:{relay_port}/v1/chat/completions",
               HEALTHYKEEP_PLATFORM_DEEPSEEK_FILES_URL=f"https://localhost:{relay_port}/deepseek/files",
               HEALTHYKEEP_PERSONAL_DEEPSEEK_FILES_URL=f"https://localhost:{personal_port}/files",
               HEALTHYKEEP_PERSONAL_DEEPSEEK_URL=f"https://localhost:{personal_port}/v1/chat/completions",
               TEST_PERSONAL_PORT=str(personal_port), HEALTHYKEEP_PERSONAL_GPT_URL=f"https://localhost:{personal_port}/v1/chat/completions")
    # Only synthetic credentials enter the isolated database; no secret is printed.
    gateway_key = secrets.token_urlsafe(32)
    for provider in ("DeepSeek", "GPT", "RouteA", "RouteB"):
        provider_bytes = provider.encode("utf-8")
        derived = hmac.digest(env["HEALTHYKEEP_KEY_MASTER_1"].lower().encode("ascii"),
                              b"HealthyKeep/gateway/" + provider_bytes, hashlib.sha256)
        iv = secrets.token_bytes(12)
        encrypted = AESGCM(derived).encrypt(iv, gateway_key.encode("utf-8"), b"gateway:" + provider_bytes)
        sealed = iv + encrypted[-16:] + encrypted[:-16]
        sql("INSERT INTO gateway_keys(provider,sealed,key_version) VALUES(UNHEX('%s'),UNHEX('%s'),1)" %
            (provider_bytes.hex(), sealed.hex()), database)
    configured_routes = json.loads(routes.read_text())["routes"]
    for duplicate in ("routea", "gPt", "deepseek"):
        invalid = work / "invalid-routes.json"
        invalid.write_text(json.dumps({"routes": [configured_routes[0], {**configured_routes[1], "id": duplicate}]}))
        invalid_env = {**env, "HEALTHYKEEP_MODEL_ROUTES": str(invalid)}
        rejected = subprocess.run([binary, "--config", app_config], env=invalid_env,
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=15)
        if rejected.returncode == 0:
            raise RuntimeError(f"Case-insensitive duplicate route {duplicate} was accepted")
    stack.enter_context(service("healthykeep", [binary, "--config", app_config], api_port, work, env))
    personal_config = work / "personal-only.toml"
    personal_config.write_text(config.replace(f"port = {api_port}", f"port = {byok_api}"))
    personal_env = {k: v for k, v in env.items() if k not in ("HEALTHYKEEP_GPT_MODEL", "HEALTHYKEEP_GPT_DOCUMENTS")}
    stack.enter_context(service("healthykeep-personal", [binary, "--config", personal_config], byok_api, work, personal_env))
    username = "admin_" + secrets.token_hex(6)
    fixture = work / "admin.json"
    credentials = json.dumps({"username": username, "password": secrets.token_urlsafe(24)}).encode()
    fixture.write_bytes(credentials)
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    register = urllib.request.Request(f"http://{HOST}:{api_port}/api/auth/register", data=credentials,
                                      headers={"Content-Type": "application/json"})
    with closing(opener.open(register, timeout=10)) as response:
        if json.load(response).get("status") != "pending":
            raise RuntimeError("Test administrator registration failed")
    changed = sql("UPDATE accounts a JOIN members m ON m.id=a.member_id SET a.status='approved', a.is_admin=1 "
                  f"WHERE m.name='{username}'; SELECT ROW_COUNT();", database)
    if changed != "1":
        raise RuntimeError("Expected to approve one test administrator")
    check_flow("direct HTTP", api_port, env, fixture, gateway_key)

    def stored_secret(name, version):
        stored = sql("SELECT HEX(sealed) FROM process_secrets WHERE name=UNHEX('%s') AND version=%d"
                     % (name.encode().hex(), version), database)
        if not stored:
            raise RuntimeError("Missing process secret")
        blob = bytes.fromhex(stored)
        kek = hmac.digest(env["HEALTHYKEEP_PROCESS_WRAPPING_KEY"].encode("ascii"), b"HealthyKeep/process-secret/v1", hashlib.sha256)
        aad = f"{name}/{version}".encode("ascii")
        ciphertext = blob[28:] + blob[12:28]
        database_key = hmac.digest(db_password.encode("utf-8"), b"HealthyKeep/process-secret/v1", hashlib.sha256)
        try:
            AESGCM(database_key).decrypt(blob[:12], ciphertext, aad)
        except InvalidTag:
            pass
        else:
            raise RuntimeError("Database credentials unexpectedly unlocked a process secret")
        return AESGCM(kek).decrypt(blob[:12], ciphertext, aad)

    if stored_secret("key-master", 1) != env["HEALTHYKEEP_KEY_MASTER_1"].lower().encode("ascii"):
        raise RuntimeError("Stored root key does not match the startup value")
    if stored_secret("key-master", 2) != env["HEALTHYKEEP_KEY_MASTER_2"].lower().encode("ascii"):
        raise RuntimeError("Stored root key does not match the startup value")
    if stored_secret("tls-proxy", 0) != env["HEALTHYKEEP_TLS_PROXY_TOKEN"].encode("ascii"):
        raise RuntimeError("Stored TLS proxy token does not match the startup value")
    if sql("SELECT COUNT(*) FROM process_secrets WHERE name=UNHEX('%s')" % "redis-auth".encode().hex(), database) != "0":
        raise RuntimeError("Unexpected Redis credential row")

    site = (ROOT / "frontend/web/nginx.conf.example").read_text()
    if site.count("proxy_pass http://127.0.0.1:8766;") != 1:
        raise RuntimeError("Cannot locate the HealthyKeep upstream in the nginx example")
    site = site.replace("proxy_pass http://127.0.0.1:8766;", f"proxy_pass http://{HOST}:{api_port};")
    temp_paths = "\n".join(f"{kind}_temp_path {kind};" for kind in ("client_body", "proxy", "fastcgi", "scgi", "uwsgi"))
    nginx_config = work / "nginx.conf"
    secure_site = site.replace('proxy_set_header X-HealthyKeep-Tls "";',
                               'proxy_set_header X-HealthyKeep-Tls ' + env["HEALTHYKEEP_TLS_PROXY_TOKEN"] + ';')
    tls_server = f"server {{ listen {HOST}:{tls_port} ssl; ssl_certificate {cert}; ssl_certificate_key {key}; {secure_site} }}"
    personal_server = tls_server.replace(f"listen {HOST}:{tls_port} ssl", f"listen {HOST}:{byok_tls} ssl").replace(
        f"proxy_pass http://{HOST}:{api_port};", f"proxy_pass http://{HOST}:{byok_api};")
    nginx_config.write_text("worker_processes 1; pid nginx.pid; error_log stderr; events {}\n"
        "http { log_format check '$status upstream=$upstream_status'; access_log status.log check;\n"
        f"{temp_paths}\nserver {{listen {HOST}:{proxy_port};\n{site}\n}} {tls_server} {personal_server} }}\n")
    stack.enter_context(service("nginx", ["nginx", "-p", str(work) + "/", "-c", nginx_config,
                                          "-g", "daemon off;"], proxy_port, work))
    # Both transports exercise the same fixture administrator and need a fresh allowance.
    sql("DELETE FROM model_route_usage WHERE member=(SELECT id FROM members "
        f"WHERE name='{username}') AND importing=0", database)
    check_flow("nginx HTTP and Redis expiry", proxy_port, env, fixture, gateway_key, ttl=True)
    sql("INSERT INTO recognition_usage(member,day,count) SELECT id,DATE(UTC_TIMESTAMP()+INTERVAL 8 HOUR),12 "
        f"FROM members WHERE name='{username}' ON DUPLICATE KEY UPDATE count=12", database)
    sql("UPDATE model_route_usage SET count=12 WHERE member=(SELECT id FROM members "
        f"WHERE name='{username}') AND day=DATE(UTC_TIMESTAMP()+INTERVAL 8 HOUR) AND importing=1", database)
    subprocess.run(["node", ROOT / "backend/tests/byok-flow.mjs", fixture, str(tls_port), str(proxy_port), str(byok_tls)],
                   env=env, check=True, timeout=360)
    # Search isolated runtime artifacts without printing matching content or paths.
    needles = [gateway_key.encode("utf-8"), env["HEALTHYKEEP_PROCESS_WRAPPING_KEY"].encode("ascii"), env["HEALTHYKEEP_KEY_MASTER_1"].lower().encode("ascii"),
               env["HEALTHYKEEP_KEY_MASTER_2"].lower().encode("ascii")]
    overlap = max(len(item) for item in needles) - 1
    for artifact in work.rglob("*"):
        if not artifact.is_file():
            continue
        with artifact.open("rb") as stream:
            tail = b""
            while chunk := stream.read(65536):
                data = tail + chunk
                if any(needle in data for needle in needles):
                    raise RuntimeError("Synthetic credential leaked into a runtime artifact")
                tail = data[-overlap:]
    statuses = (work / "status.log").read_text().splitlines()
    if "413 upstream=-" not in statuses or "200 upstream=200" not in statuses:
        raise RuntimeError("Missing nginx size-limit or forwarding result")


if __name__ == "__main__":
    if os.getuid() == 0:
        raise SystemExit("Run as an ordinary Linux user so mysqld can run in the temporary directory.")
    for command in ("node", "mysql", "mysqld", "redis-server", "nginx", "openssl"):
        if not shutil.which(command):
            raise SystemExit(f"{command} is required on PATH")
    binary = Path(os.environ.get("HK_TEST_BINARY", ROOT / "backend/deploy/bin/healthykeep")).resolve()
    if not os.access(binary, os.X_OK):
        raise SystemExit(f"Build the Linux healthykeep target first: {binary}")
    os.umask(0o077)
    with TemporaryDirectory(prefix="hk-flow-") as directory, ExitStack() as services:
        run(Path(directory), services, binary)
    print("PASS: direct HTTP, nginx, Redis expiry and upload limits. Test services stopped.")
