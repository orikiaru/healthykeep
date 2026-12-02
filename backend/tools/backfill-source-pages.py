"""Backfill PDF pages in a stopped HealthyKeep database; reruns fill missing pages."""
import os
import shutil
import subprocess
import sys
import tempfile

import pymysql


MAX_PAGE_BYTES = 16777215
MAX_PAGES = 0xffffffff


class InvalidPdf(Exception):
    pass


def run_qpdf(args, source, output):
    source.seek(0)
    command = ["prlimit", "--as=536870912", "--cpu=10", "--fsize=16777215", "--", "qpdf", *args]
    try:
        result = subprocess.run(command, stdin=source, stdout=output, stderr=subprocess.DEVNULL, timeout=30)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise InvalidPdf() from error
    if result.returncode not in (0, 3):
        raise InvalidPdf()


def backfill_source(cursor, source_id, member, original):
    with tempfile.TemporaryFile() as source:
        source.write(original)
        source.flush()
        with tempfile.TemporaryFile() as count_output:
            run_qpdf(["--show-npages", "/proc/self/fd/0"], source, count_output)
            count_output.seek(0)
            try:
                count = int(count_output.read(32).strip())
            except ValueError as error:
                raise InvalidPdf() from error
        if not 1 <= count <= MAX_PAGES:
            raise InvalidPdf()
        cursor.execute("SELECT page_number FROM source_pages WHERE source_id=%s AND member=%s", (source_id, member))
        existing = {row[0] for row in cursor.fetchall()}
        inserted = 0
        for page in range(1, count + 1):
            if page in existing:
                continue
            with tempfile.TemporaryFile() as output:
                run_qpdf(["--empty", "--pages", "/proc/self/fd/0", str(page), "--", "-"], source, output)
                size = output.tell()
                if not 0 < size <= MAX_PAGE_BYTES:
                    raise InvalidPdf()
                output.seek(0)
                data = output.read()
            cursor.execute("INSERT INTO source_pages(source_id,page_number,member,document) VALUES(%s,%s,%s,%s)",
                           (source_id, page, member, data))
            inserted += 1
        return inserted


def main():
    if not shutil.which("qpdf") or not shutil.which("prlimit"):
        raise RuntimeError("Required PDF tools unavailable")
    ca = os.environ.get("HEALTHYKEEP_MYSQL_CA")
    connection = pymysql.connect(host=os.environ.get("HEALTHYKEEP_MYSQL_HOST", "127.0.0.1"),
                                 port=int(os.environ.get("HEALTHYKEEP_MYSQL_PORT", "3306")),
                                 user=os.environ["HEALTHYKEEP_MYSQL_USER"],
                                 password=os.environ["HEALTHYKEEP_MYSQL_PASSWORD"],
                                 database=os.environ.get("HEALTHYKEEP_MYSQL_DATABASE", "healthykeep"),
                                 ssl_ca=ca, ssl_verify_cert=bool(ca), ssl_verify_identity=bool(ca))
    processed = failed = pages = last_id = 0
    try:
        with connection.cursor() as cursor:
            cursor.execute("SELECT COUNT(*) FROM source_page_uploads u "
                           "JOIN report_sources s ON s.id=u.source_id AND s.member=u.member "
                           "JOIN source_files f ON f.id=s.file_id AND f.member=s.member "
                           "WHERE f.mime_type='application/pdf' AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP())")
            skipped = cursor.fetchone()[0]
            connection.rollback()
            while True:
                cursor.execute("SELECT s.id,s.member,f.original FROM report_sources s "
                               "JOIN source_files f ON f.id=s.file_id AND f.member=s.member "
                               "WHERE s.id>%s AND f.mime_type='application/pdf' "
                               "AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) "
                               "AND NOT EXISTS (SELECT 1 FROM source_page_uploads u WHERE u.source_id=s.id AND u.member=s.member) "
                               "ORDER BY s.id LIMIT 1", (last_id,))
                row = cursor.fetchone()
                if row is None:
                    connection.rollback()
                    break
                source_id, member, original = row
                last_id = source_id
                try:
                    added = backfill_source(cursor, source_id, member, original)
                    connection.commit()
                    processed += 1
                    pages += added
                except InvalidPdf:
                    connection.rollback()
                    failed += 1
    finally:
        connection.close()
    print(f"PDF sources completed: {processed}; failed: {failed}; upload in progress: {skipped}; pages added: {pages}")
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception:
        print("Page backfill failed; database or tool setup error.", file=sys.stderr)
        sys.exit(1)
