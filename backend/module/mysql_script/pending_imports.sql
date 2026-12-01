-- oi-mysql-history-v1 [{"columns":[{"name":"source_id","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":false},{"name":"member","sql":"BIGINT UNSIGNED","seq":1,"type":"uint64_t","json":false,"auto":false},{"name":"draft","sql":"MEDIUMTEXT","seq":2,"type":"std::string","json":false,"auto":false},{"name":"created_at","sql":"BIGINT UNSIGNED","seq":3,"type":"uint64_t","json":false,"auto":false}],"primary":["source_id"],"indexes":{"idx_pending_member":{"unique":false,"columns":["member","source_id"]}}}]
-- oi-mysql-sha256 a28b7d97167c40dc67bf585c3d310ffbaaa4077da46c74672d25033d501c87fb
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `pending_imports` (
    `source_id` BIGINT UNSIGNED NOT NULL,
    `member` BIGINT UNSIGNED NOT NULL,
    `draft` MEDIUMTEXT NOT NULL,
    `created_at` BIGINT UNSIGNED NOT NULL,
    PRIMARY KEY (`source_id`),
    INDEX `idx_pending_member` (`member`, `source_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('source_id', 'bigint unsigned', 0),
    ('member', 'bigint unsigned', 0),
    ('draft', 'mediumtext', 0),
    ('created_at', 'bigint unsigned', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'pending_imports'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'source_id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND INDEX_NAME = 'idx_pending_member' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'source_id')) AND NON_UNIQUE = 1
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index idx_pending_member differs from protocol', NULL));
SELECT CONCAT('pending_imports: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [source_id, member, draft, created_at], indexes [idx_pending_member]
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND COLUMN_NAME = 'member'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `member` BIGINT UNSIGNED NOT NULL AFTER `source_id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND COLUMN_NAME = 'draft'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `draft` MEDIUMTEXT NOT NULL AFTER `member`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND COLUMN_NAME = 'created_at'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `created_at` BIGINT UNSIGNED NOT NULL AFTER `draft`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'pending_imports' AND INDEX_NAME = 'idx_pending_member'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD INDEX `idx_pending_member` (`member`, `source_id`)'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `pending_imports` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
