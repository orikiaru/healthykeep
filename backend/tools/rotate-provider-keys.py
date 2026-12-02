"""Re-encrypt personal and gateway credentials under HEALTHYKEEP_KEY_VERSION.

Requires PyMySQL and cryptography. Switch all writers to the new version first,
retaining the old master keys until this command completes successfully.
"""
import hashlib
import hmac
import os
import secrets
import sys
from ctypes import CDLL, c_ulong

import pymysql
from cryptography.hazmat.primitives.ciphers.aead import AESGCM


def storage_cipher(version, identity):
    master = os.environ[f"HEALTHYKEEP_KEY_MASTER_{version}"].lower()
    if len(master) != 64 or len(bytes.fromhex(master)) != 32:
        raise ValueError("Invalid master key configuration")
    return AESGCM(hmac.digest(master.encode("ascii"), identity, hashlib.sha256))


def reencrypt(sealed, identity, aad, old_version, version):
    old = storage_cipher(old_version, identity)
    plain = old.decrypt(sealed[:12], sealed[28:] + sealed[12:28], aad)
    new = storage_cipher(version, identity)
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
    ca = os.environ.get("HEALTHYKEEP_MYSQL_CA")
    db = pymysql.connect(host=os.environ.get("HEALTHYKEEP_MYSQL_HOST", "127.0.0.1"),
                         port=int(os.environ.get("HEALTHYKEEP_MYSQL_PORT", "3306")),
                         user=os.environ["HEALTHYKEEP_MYSQL_USER"],
                         password=os.environ["HEALTHYKEEP_MYSQL_PASSWORD"],
                         database=os.environ.get("HEALTHYKEEP_MYSQL_DATABASE", "healthykeep"),
                         ssl_ca=ca, ssl_verify_cert=bool(ca), ssl_verify_identity=bool(ca))
    count = 0
    gateway_count = 0
    with db, db.cursor() as cursor:
        while True:
            cursor.execute("SELECT k.member,k.provider,k.sealed,k.key_version,m.digest "
                           "FROM provider_keys k JOIN members m ON m.id=k.member "
                           "WHERE k.key_version<>%s LIMIT 1 FOR UPDATE", (version,))
            row = cursor.fetchone()
            if row is None:
                break
            member, provider, sealed, old_version, digest = row
            identity = b"HealthyKeep/member/" + str(member).encode() + b"/" + digest
            updated = reencrypt(sealed, identity, provider, old_version, version)
            cursor.execute("UPDATE provider_keys SET sealed=%s,key_version=%s WHERE member=%s AND provider=%s",
                           (updated, version, member, provider))
            if cursor.rowcount != 1:
                raise ValueError("Credential update failed")
            count += 1
        while True:
            cursor.execute("SELECT provider,sealed,key_version FROM gateway_keys "
                           "WHERE key_version<>%s LIMIT 1 FOR UPDATE", (version,))
            row = cursor.fetchone()
            if row is None:
                break
            provider, sealed, old_version = row
            provider_bytes = provider if isinstance(provider, bytes) else provider.encode("utf-8")
            updated = reencrypt(sealed, b"HealthyKeep/gateway/" + provider_bytes,
                                b"gateway:" + provider_bytes, old_version, version)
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
