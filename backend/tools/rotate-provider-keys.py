"""Re-encrypt personal and gateway credentials under HEALTHYKEEP_KEY_VERSION.

Requires PyMySQL and cryptography. Switch all writers to the new version first,
retaining the old master keys until this command completes successfully.
Master keys are read from process_secrets. A missing row is imported from
HEALTHYKEEP_KEY_MASTER_<n> and is not overwritten once stored.
"""
import hashlib
import hmac
import os
import secrets
import sys
from ctypes import CDLL, c_ulong

import pymysql
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

PROCESS_DOMAIN = b"HealthyKeep/process-secret/v1"


def validated_master(text):
    master = text.lower()
    if len(master) != 64 or any(character not in "0123456789abcdef" for character in master):
        raise ValueError("Invalid master key configuration")
    return master


def open_process_secret(kek, sealed, name, version):
    if len(sealed) <= 28:
        raise ValueError("Process secret is incomplete")
    aad = f"{name}/{version}".encode("ascii")
    return AESGCM(kek).decrypt(sealed[:12], sealed[28:] + sealed[12:28], aad)


def seal_process_secret(kek, plain, name, version):
    aad = f"{name}/{version}".encode("ascii")
    iv = secrets.token_bytes(12)
    encrypted = AESGCM(kek).encrypt(iv, plain, aad)
    return iv + encrypted[-16:] + encrypted[:-16]


def master_from_store(cursor, kek, version):
    cursor.execute("SELECT sealed FROM process_secrets WHERE name=%s AND version=%s", ("key-master", version))
    row = cursor.fetchone()
    if row is None:
        raw = os.environ.get(f"HEALTHYKEEP_KEY_MASTER_{version}")
        if not raw:
            raise ValueError("Invalid master key configuration")
        master = validated_master(raw)
        sealed = seal_process_secret(kek, master.encode("ascii"), "key-master", version)
        cursor.execute("INSERT IGNORE INTO process_secrets(name,version,sealed) VALUES(%s,%s,%s)",
                       ("key-master", version, sealed))
        if cursor.rowcount != 0:
            return master
        cursor.execute("SELECT sealed FROM process_secrets WHERE name=%s AND version=%s", ("key-master", version))
        row = cursor.fetchone()
        if row is None:
            raise ValueError("Process secret was not stored")
    try:
        return validated_master(open_process_secret(kek, bytes(row[0]), "key-master", version).decode("ascii"))
    except (UnicodeDecodeError, ValueError):
        raise ValueError("Invalid master key configuration") from None


def ensure_masters(db, versions):
    wrapping_key = validated_master(os.environ.pop("HEALTHYKEEP_PROCESS_WRAPPING_KEY"))
    kek = bytearray(hmac.digest(wrapping_key.encode("ascii"), PROCESS_DOMAIN, hashlib.sha256))
    masters = {}
    try:
        with db.cursor() as cursor:
            for version in sorted(versions):
                masters[version] = master_from_store(cursor, kek, version)
        db.commit()
    except Exception:
        db.rollback()
        raise
    else:
        for version in versions:
            os.environ.pop(f"HEALTHYKEEP_KEY_MASTER_{version}", None)
    finally:
        for index in range(len(kek)):
            kek[index] = 0
    return masters


def storage_cipher(masters, version, identity):
    return AESGCM(hmac.digest(masters[version].encode("ascii"), identity, hashlib.sha256))


def reencrypt(sealed, identity, aad, old_version, version, masters):
    old = storage_cipher(masters, old_version, identity)
    plain = old.decrypt(sealed[:12], sealed[28:] + sealed[12:28], aad)
    new = storage_cipher(masters, version, identity)
    iv = secrets.token_bytes(12)
    encrypted = new.encrypt(iv, plain, aad)
    if not hmac.compare_digest(plain, new.decrypt(iv, encrypted, aad)):
        raise ValueError("Credential verification failed")
    return iv + encrypted[-16:] + encrypted[:-16]


def rotate():
    # Linux prctl(PR_SET_DUMPABLE, 0) also disables piped core dumps.
    libc = CDLL(None)
    if libc.prctl(4, c_ulong(0), c_ulong(0), c_ulong(0), c_ulong(0)) != 0:
        raise RuntimeError("Could not disable core dumps")
    if os.environ.get("HEALTHYKEEP_LOCK_MEMORY") == "1":
        # MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT
        if libc.mlockall(1 | 2 | 4) != 0:
            raise RuntimeError("Could not lock process memory")
    version = int(os.environ["HEALTHYKEEP_KEY_VERSION"])
    if not 0 < version <= 0xffffffff:
        raise ValueError("Invalid target version")
    password = os.environ.pop("HEALTHYKEEP_MYSQL_PASSWORD")
    ca = os.environ.get("HEALTHYKEEP_MYSQL_CA")
    db = pymysql.connect(host=os.environ.get("HEALTHYKEEP_MYSQL_HOST", "127.0.0.1"),
                         port=int(os.environ.get("HEALTHYKEEP_MYSQL_PORT", "3306")),
                         user=os.environ["HEALTHYKEEP_MYSQL_USER"],
                         password=password,
                         database=os.environ.get("HEALTHYKEEP_MYSQL_DATABASE", "healthykeep"),
                         ssl_ca=ca, ssl_verify_cert=bool(ca), ssl_verify_identity=bool(ca))
    with db.cursor() as cursor:
        cursor.execute("SELECT DISTINCT key_version FROM provider_keys")
        versions = {row[0] for row in cursor.fetchall()}
        cursor.execute("SELECT DISTINCT key_version FROM gateway_keys")
        versions.update(row[0] for row in cursor.fetchall())
    versions.add(version)
    masters = ensure_masters(db, versions)
    del password
    count = 0
    gateway_count = 0
    with db, db.cursor() as cursor:
        while True:
            cursor.execute("SELECT k.member,k.provider,k.sealed,k.key_version,m.digest,r.personal_url "
                           "FROM provider_keys k JOIN members m ON m.id=k.member "
                           "LEFT JOIN model_routes r ON r.id=k.provider AND r.source='dynamic' "
                           "WHERE k.key_version<>%s LIMIT 1 FOR UPDATE", (version,))
            row = cursor.fetchone()
            if row is None:
                break
            member, provider, sealed, old_version, digest, endpoint = row
            identity = b"HealthyKeep/member/" + str(member).encode() + b"/" + digest
            aad = provider if endpoint is None else provider + b"|" + endpoint
            updated = reencrypt(sealed, identity, aad, old_version, version, masters)
            cursor.execute("UPDATE provider_keys SET sealed=%s,key_version=%s WHERE member=%s AND provider=%s",
                           (updated, version, member, provider))
            if cursor.rowcount != 1:
                raise ValueError("Credential update failed")
            count += 1
        while True:
            cursor.execute("SELECT k.provider,k.sealed,k.key_version,r.platform_url FROM gateway_keys k "
                           "LEFT JOIN model_routes r ON r.id=k.provider AND r.source='dynamic' "
                           "WHERE k.key_version<>%s LIMIT 1 FOR UPDATE", (version,))
            row = cursor.fetchone()
            if row is None:
                break
            provider, sealed, old_version, endpoint = row
            provider_bytes = provider if isinstance(provider, bytes) else provider.encode("utf-8")
            aad = b"gateway:" + provider_bytes
            if endpoint is not None:
                aad += b"|" + endpoint
            updated = reencrypt(sealed, b"HealthyKeep/gateway/" + provider_bytes, aad, old_version, version, masters)
            cursor.execute("UPDATE gateway_keys SET sealed=%s,key_version=%s WHERE provider=%s",
                           (updated, version, provider))
            if cursor.rowcount != 1:
                raise ValueError("Credential update failed")
            gateway_count += 1
        db.commit()
    print(f"Rotated {count} personal and {gateway_count} gateway credential(s).")


if __name__ == "__main__":
    try:
        rotate()
    except Exception as error:
        # Driver exceptions may include values supplied by the remote server.
        sys.exit(f"Credential rotation failed ({type(error).__name__}).")
