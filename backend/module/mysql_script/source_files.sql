-- oi-mysql-history-v1 [{"columns":[{"name":"id","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":true},{"name":"member","sql":"BIGINT UNSIGNED","seq":1,"type":"uint64_t","json":false,"auto":false},{"name":"sha256","sql":"VARBINARY(64)","seq":2,"type":"std::string","json":false,"auto":false},{"name":"mime_type","sql":"VARCHAR(40)","seq":3,"type":"std::string","json":false,"auto":false},{"name":"original","sql":"MEDIUMBLOB","seq":4,"type":"Bytes","json":false,"auto":false},{"name":"thumbnail","sql":"MEDIUMBLOB","seq":5,"type":"Bytes","json":false,"auto":false},{"name":"has_thumbnail","sql":"TINYINT","seq":6,"type":"bool","json":false,"auto":false}],"primary":["id"],"indexes":{"uq_source_file_hash":{"unique":true,"columns":["member","sha256"]}}}]
-- oi-mysql-sha256 0cda4fc818a7b906f5a7c5e80d9cd5e8309bf9dc50018bdca9c14cccc20d3b5e
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `source_files` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `member` BIGINT UNSIGNED NOT NULL,
    `sha256` VARBINARY(64) NOT NULL,
    `mime_type` VARCHAR(40) NOT NULL,
    `original` MEDIUMBLOB NOT NULL,
    `thumbnail` MEDIUMBLOB NOT NULL,
    `has_thumbnail` TINYINT NOT NULL,
    PRIMARY KEY (`id`),
    UNIQUE INDEX `uq_source_file_hash` (`member`, `sha256`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('id', 'bigint unsigned', 1),
    ('member', 'bigint unsigned', 0),
    ('sha256', 'varbinary(64)', 0),
    ('mime_type', 'varchar(40)', 0),
    ('original', 'mediumblob', 0),
    ('thumbnail', 'mediumblob', 0),
    ('has_thumbnail', 'tinyint', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'source_files'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND INDEX_NAME = 'uq_source_file_hash' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'sha256')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index uq_source_file_hash differs from protocol', NULL));
SELECT CONCAT('source_files: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [id, member, sha256, mime_type, original, thumbnail, has_thumbnail], indexes [uq_source_file_hash]
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND COLUMN_NAME = 'member'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `member` BIGINT UNSIGNED NOT NULL AFTER `id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND COLUMN_NAME = 'sha256'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `sha256` VARBINARY(64) NOT NULL AFTER `member`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND COLUMN_NAME = 'mime_type'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `mime_type` VARCHAR(40) NOT NULL AFTER `sha256`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND COLUMN_NAME = 'original'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `original` MEDIUMBLOB NOT NULL AFTER `mime_type`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND COLUMN_NAME = 'thumbnail'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `thumbnail` MEDIUMBLOB NOT NULL AFTER `original`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND COLUMN_NAME = 'has_thumbnail'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `has_thumbnail` TINYINT NOT NULL AFTER `thumbnail`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'source_files' AND INDEX_NAME = 'uq_source_file_hash'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD UNIQUE INDEX `uq_source_file_hash` (`member`, `sha256`)'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `source_files` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
