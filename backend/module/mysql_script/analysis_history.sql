-- oi-mysql-history-v1 [{"columns":[{"name":"id","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":true},{"name":"member","sql":"BIGINT UNSIGNED","seq":1,"type":"uint64_t","json":false,"auto":false},{"name":"fingerprint","sql":"VARBINARY(64)","seq":2,"type":"std::string","json":false,"auto":false},{"name":"title","sql":"VARCHAR(120)","seq":3,"type":"std::string","json":false,"auto":false},{"name":"provider","sql":"VARCHAR(32)","seq":4,"type":"std::string","json":false,"auto":false},{"name":"scope","sql":"VARCHAR(16)","seq":5,"type":"std::string","json":false,"auto":false},{"name":"through_day","sql":"VARCHAR(10)","seq":6,"type":"std::string","json":false,"auto":false},{"name":"context_day","sql":"TEXT","seq":7,"type":"std::string","json":false,"auto":false},{"name":"created_at","sql":"BIGINT UNSIGNED","seq":8,"type":"uint64_t","json":false,"auto":false}],"primary":["id"],"indexes":{"uq_analysis_fingerprint":{"unique":true,"columns":["member","fingerprint"]},"idx_analysis_member_id":{"unique":false,"columns":["member","id"]}}}]
-- oi-mysql-sha256 1d2468de2d112254be035d55cacb2c768c015f5294690a9e01e0cd40ce9fc4ce
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `analysis_history` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `member` BIGINT UNSIGNED NOT NULL,
    `fingerprint` VARBINARY(64) NOT NULL,
    `title` VARCHAR(120) NOT NULL,
    `provider` VARCHAR(32) NOT NULL,
    `scope` VARCHAR(16) NOT NULL,
    `through_day` VARCHAR(10) NOT NULL,
    `context_day` TEXT NOT NULL,
    `created_at` BIGINT UNSIGNED NOT NULL,
    PRIMARY KEY (`id`),
    UNIQUE INDEX `uq_analysis_fingerprint` (`member`, `fingerprint`),
    INDEX `idx_analysis_member_id` (`member`, `id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('id', 'bigint unsigned', 1),
    ('member', 'bigint unsigned', 0),
    ('fingerprint', 'varbinary(64)', 0),
    ('title', 'varchar(120)', 0),
    ('provider', 'varchar(32)', 0),
    ('scope', 'varchar(16)', 0),
    ('through_day', 'varchar(10)', 0),
    ('context_day', 'text', 0),
    ('created_at', 'bigint unsigned', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'analysis_history'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND INDEX_NAME = 'uq_analysis_fingerprint' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'fingerprint')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index uq_analysis_fingerprint differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND INDEX_NAME = 'idx_analysis_member_id' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'id')) AND NON_UNIQUE = 1
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index idx_analysis_member_id differs from protocol', NULL));
SELECT CONCAT('analysis_history: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [id, member, fingerprint, title, provider, scope, through_day, context_day, created_at], indexes [uq_analysis_fingerprint, idx_analysis_member_id]
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'member'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `member` BIGINT UNSIGNED NOT NULL AFTER `id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'fingerprint'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `fingerprint` VARBINARY(64) NOT NULL AFTER `member`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'title'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `title` VARCHAR(120) NOT NULL AFTER `fingerprint`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'provider'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `provider` VARCHAR(32) NOT NULL AFTER `title`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'scope'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `scope` VARCHAR(16) NOT NULL AFTER `provider`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'through_day'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `through_day` VARCHAR(10) NOT NULL AFTER `scope`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'context_day'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `context_day` TEXT NOT NULL AFTER `through_day`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND COLUMN_NAME = 'created_at'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `created_at` BIGINT UNSIGNED NOT NULL AFTER `context_day`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND INDEX_NAME = 'uq_analysis_fingerprint'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD UNIQUE INDEX `uq_analysis_fingerprint` (`member`, `fingerprint`)'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_history' AND INDEX_NAME = 'idx_analysis_member_id'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD INDEX `idx_analysis_member_id` (`member`, `id`)'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `analysis_history` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
