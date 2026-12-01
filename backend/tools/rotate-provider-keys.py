"""Re-encrypt member provider credentials under HEALTHYKEEP_KEY_VERSION.

Requires PyMySQL and cryptography. Switch all writers to the new version first,
retaining the old master keys until this command completes successfully.
"""
import hashlib
import hmac
import os
import secrets

import pymysql
from cryptography.hazmat.primitives.ciphers.aead import AESGCM


def member_cipher(version, member, digest):
    master = os.environ[f"HEALTHYKEEP_KEY_MASTER_{version}"].lower()
    if len(master) != 64 or len(bytes.fromhex(master)) != 32:
        raise ValueError("Invalid master key configuration")
    identity = b"HealthyKeep/member/" + str(member).encode() + b"/" + digest
    return AESGCM(hmac.digest(master.encode("ascii"), identity, hashlib.sha256))


def rotate():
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
    with db, db.cursor() as cursor:
        while True:
            cursor.execute("SELECT k.member,k.provider,k.sealed,k.key_version,m.digest "
                           "FROM provider_keys k JOIN members m ON m.id=k.member "
                           "WHERE k.key_version<>%s LIMIT 1 FOR UPDATE", (version,))
            row = cursor.fetchone()
            if row is None:
                db.commit()
                break
            member, provider, sealed, old_version, digest = row
            old = member_cipher(old_version, member, digest)
            plain = old.decrypt(sealed[:12], sealed[28:] + sealed[12:28], provider)
            new = member_cipher(version, member, digest)
            iv = secrets.token_bytes(12)
            encrypted = new.encrypt(iv, plain, provider)
            if not hmac.compare_digest(plain, new.decrypt(iv, encrypted, provider)):
                raise ValueError("Credential verification failed")
            cursor.execute("UPDATE provider_keys SET sealed=%s,key_version=%s WHERE member=%s AND provider=%s",
                           (iv + encrypted[-16:] + encrypted[:-16], version, member, provider))
            db.commit()
            count += 1
    print(f"Rotated {count} credential(s) to version {version}.")


if __name__ == "__main__":
    rotate()
