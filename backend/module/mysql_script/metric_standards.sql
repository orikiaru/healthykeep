-- oi-mysql-history-v1 [{"columns":[{"name":"code","sql":"VARBINARY(512)","seq":0,"type":"std::string","json":false,"auto":false},{"name":"group_name","sql":"VARCHAR(80)","seq":1,"type":"std::string","json":false,"auto":false},{"name":"name","sql":"VARCHAR(80)","seq":2,"type":"std::string","json":false,"auto":false},{"name":"policy","sql":"VARCHAR(16)","seq":3,"type":"std::string","json":false,"auto":false},{"name":"units","sql":"LONGTEXT","seq":4,"type":"std::vector<std::string>","json":true,"auto":false},{"name":"keywords","sql":"LONGTEXT","seq":5,"type":"std::vector<std::string>","json":true,"auto":false},{"name":"revision","sql":"BIGINT UNSIGNED","seq":6,"type":"uint64_t","json":false,"auto":false},{"name":"sex_scope","sql":"VARCHAR(8)","seq":7,"type":"std::string","json":false,"auto":false}],"primary":["code"],"indexes":{}},{"columns":[{"name":"code","sql":"VARBINARY(512)","seq":0,"type":"std::string","json":false,"auto":false},{"name":"group_name","sql":"VARCHAR(80)","seq":1,"type":"std::string","json":false,"auto":false},{"name":"name","sql":"VARCHAR(80)","seq":2,"type":"std::string","json":false,"auto":false},{"name":"policy","sql":"VARCHAR(16)","seq":3,"type":"std::string","json":false,"auto":false},{"name":"units","sql":"LONGTEXT","seq":4,"type":"std::vector<std::string>","json":true,"auto":false},{"name":"keywords","sql":"LONGTEXT","seq":5,"type":"std::vector<std::string>","json":true,"auto":false},{"name":"revision","sql":"BIGINT UNSIGNED","seq":6,"type":"uint64_t","json":false,"auto":false},{"name":"sex_scope","sql":"VARCHAR(8)","seq":7,"type":"std::string","json":false,"auto":false},{"name":"is_private","sql":"TINYINT","seq":8,"type":"bool","json":false,"auto":false}],"primary":["code"],"indexes":{}}]
-- oi-mysql-sha256 f689967d7710adde3a83c2a3c92268e5e3ff48a95ff132159c9447b086c3b15b
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `metric_standards` (
    `code` VARBINARY(512) NOT NULL,
    `group_name` VARCHAR(80) NOT NULL,
    `name` VARCHAR(80) NOT NULL,
    `policy` VARCHAR(16) NOT NULL,
    `units` LONGTEXT NOT NULL DEFAULT (0x5B5D),
    `keywords` LONGTEXT NOT NULL DEFAULT (0x5B5D),
    `revision` BIGINT UNSIGNED NOT NULL,
    `sex_scope` VARCHAR(8) NOT NULL,
    `is_private` TINYINT NOT NULL,
    PRIMARY KEY (`code`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('code', 'varbinary(512)', 0),
    ('group_name', 'varchar(80)', 0),
    ('name', 'varchar(80)', 0),
    ('policy', 'varchar(16)', 0),
    ('units', 'longtext', 0),
    ('keywords', 'longtext', 0),
    ('revision', 'bigint unsigned', 0),
    ('sex_scope', 'varchar(8)', 0),
    ('is_private', 'tinyint', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'metric_standards'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'code')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SELECT CONCAT('metric_standards: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [code, group_name, name, policy, units, keywords, revision, sex_scope], indexes []
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'group_name'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `group_name` VARCHAR(80) NOT NULL AFTER `code`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'name'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `name` VARCHAR(80) NOT NULL AFTER `group_name`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'policy'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `policy` VARCHAR(16) NOT NULL AFTER `name`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'units'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `units` LONGTEXT NOT NULL DEFAULT (0x5B5D) AFTER `policy`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'keywords'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `keywords` LONGTEXT NOT NULL DEFAULT (0x5B5D) AFTER `units`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'revision'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `revision` BIGINT UNSIGNED NOT NULL AFTER `keywords`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'sex_scope'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `sex_scope` VARCHAR(8) NOT NULL AFTER `revision`'));
-- v2: columns [is_private], indexes []
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'metric_standards' AND COLUMN_NAME = 'is_private'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `is_private` TINYINT NOT NULL AFTER `sex_scope`'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `metric_standards` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
