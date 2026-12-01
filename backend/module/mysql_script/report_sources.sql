-- oi-mysql-history-v1 [{"columns":[{"name":"id","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":true},{"name":"member","sql":"BIGINT UNSIGNED","seq":1,"type":"uint64_t","json":false,"auto":false},{"name":"file_id","sql":"BIGINT UNSIGNED","seq":2,"type":"uint64_t","json":false,"auto":false},{"name":"file_name","sql":"VARBINARY(255)","seq":3,"type":"std::string","json":false,"auto":false},{"name":"expires_at","sql":"BIGINT UNSIGNED","seq":4,"type":"uint64_t","json":false,"auto":false}],"primary":["id"],"indexes":{"idx_source_member":{"unique":false,"columns":["member","expires_at"]},"idx_source_expiry":{"unique":false,"columns":["expires_at","member"]},"idx_source_file":{"unique":false,"columns":["file_id"]}}}]
-- oi-mysql-sha256 3f159322f5a8d021a896f27b9d528aa151c796649536680fc92e8e175ace18ff
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `report_sources` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `member` BIGINT UNSIGNED NOT NULL,
    `file_id` BIGINT UNSIGNED NOT NULL,
    `file_name` VARBINARY(255) NOT NULL,
    `expires_at` BIGINT UNSIGNED NOT NULL,
    PRIMARY KEY (`id`),
    INDEX `idx_source_member` (`member`, `expires_at`),
    INDEX `idx_source_expiry` (`expires_at`, `member`),
    INDEX `idx_source_file` (`file_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('id', 'bigint unsigned', 1),
    ('member', 'bigint unsigned', 0),
    ('file_id', 'bigint unsigned', 0),
    ('file_name', 'varbinary(255)', 0),
    ('expires_at', 'bigint unsigned', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'report_sources'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'idx_source_member' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'expires_at')) AND NON_UNIQUE = 1
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index idx_source_member differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'idx_source_expiry' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'expires_at') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'member')) AND NON_UNIQUE = 1
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index idx_source_expiry differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'idx_source_file' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'file_id')) AND NON_UNIQUE = 1
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'index idx_source_file differs from protocol', NULL));
SELECT CONCAT('report_sources: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [id, member, file_id, file_name, expires_at], indexes [idx_source_member, idx_source_expiry, idx_source_file]
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND COLUMN_NAME = 'member'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `member` BIGINT UNSIGNED NOT NULL AFTER `id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND COLUMN_NAME = 'file_id'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `file_id` BIGINT UNSIGNED NOT NULL AFTER `member`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND COLUMN_NAME = 'file_name'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `file_name` VARBINARY(255) NOT NULL AFTER `file_id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND COLUMN_NAME = 'expires_at'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `expires_at` BIGINT UNSIGNED NOT NULL AFTER `file_name`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'idx_source_member'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD INDEX `idx_source_member` (`member`, `expires_at`)'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'idx_source_expiry'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD INDEX `idx_source_expiry` (`expires_at`, `member`)'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_sources' AND INDEX_NAME = 'idx_source_file'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD INDEX `idx_source_file` (`file_id`)'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `report_sources` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
