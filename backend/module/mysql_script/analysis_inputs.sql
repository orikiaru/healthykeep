-- oi-mysql-history-v1 [{"columns":[{"name":"member","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":false},{"name":"fingerprint","sql":"VARBINARY(64)","seq":1,"type":"std::string","json":false,"auto":false},{"name":"report_id","sql":"BIGINT UNSIGNED","seq":2,"type":"uint64_t","json":false,"auto":false},{"name":"revision","sql":"INT UNSIGNED","seq":3,"type":"uint32_t","json":false,"auto":false}],"primary":["member","fingerprint","report_id"],"indexes":{"idx_input_report":{"unique":false,"columns":["member","report_id"]}}}]
-- oi-mysql-sha256 15d5c86d3484da712431a9be209a454c9272fe01664f3709d13691cab5aafa31
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `analysis_inputs` (
    `member` BIGINT UNSIGNED NOT NULL,
    `fingerprint` VARBINARY(64) NOT NULL,
    `report_id` BIGINT UNSIGNED NOT NULL,
    `revision` INT UNSIGNED NOT NULL,
    PRIMARY KEY (`member`, `fingerprint`, `report_id`),
    INDEX `idx_input_report` (`member`, `report_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('member', 'bigint unsigned', 0),
    ('fingerprint', 'varbinary(64)', 0),
    ('report_id', 'bigint unsigned', 0),
    ('revision', 'int unsigned', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'analysis_inputs'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_inputs' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_inputs' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_inputs' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 3 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'fingerprint') OR (SEQ_IN_INDEX = 3 AND BINARY COLUMN_NAME = 'report_id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 3), 'primary key differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_inputs' AND INDEX_NAME = 'idx_input_report' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'report_id')) AND NON_UNIQUE = 1
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index idx_input_report differs from protocol', NULL));
SELECT CONCAT('analysis_inputs: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [member, fingerprint, report_id, revision], indexes [idx_input_report]
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_inputs' AND COLUMN_NAME = 'revision'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `revision` INT UNSIGNED NOT NULL AFTER `report_id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'analysis_inputs' AND INDEX_NAME = 'idx_input_report'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD INDEX `idx_input_report` (`member`, `report_id`)'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `analysis_inputs` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
