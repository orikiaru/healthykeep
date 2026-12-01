-- oi-mysql-history-v1 [{"columns":[{"name":"report_id","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":false},{"name":"pos","sql":"INT UNSIGNED","seq":1,"type":"uint32_t","json":false,"auto":false},{"name":"code","sql":"LONGBLOB","seq":2,"type":"std::string","json":false,"auto":false},{"name":"name","sql":"LONGBLOB","seq":3,"type":"std::string","json":false,"auto":false},{"name":"value","sql":"LONGBLOB","seq":4,"type":"std::string","json":false,"auto":false},{"name":"unit","sql":"LONGBLOB","seq":5,"type":"std::string","json":false,"auto":false},{"name":"reference","sql":"LONGBLOB","seq":6,"type":"std::string","json":false,"auto":false},{"name":"parsed","sql":"TEXT","seq":7,"type":"std::string","json":false,"auto":false}],"primary":["report_id","pos"],"indexes":{}}]
-- oi-mysql-sha256 851b76ad4bda1f2addd53b650b223622152c19dd23f1a90e331d34ad6a92c8c4
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `report_metrics` (
    `report_id` BIGINT UNSIGNED NOT NULL,
    `pos` INT UNSIGNED NOT NULL,
    `code` LONGBLOB NOT NULL,
    `name` LONGBLOB NOT NULL,
    `value` LONGBLOB NOT NULL,
    `unit` LONGBLOB NOT NULL,
    `reference` LONGBLOB NOT NULL,
    `parsed` TEXT NOT NULL,
    PRIMARY KEY (`report_id`, `pos`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('report_id', 'bigint unsigned', 0),
    ('pos', 'int unsigned', 0),
    ('code', 'longblob', 0),
    ('name', 'longblob', 0),
    ('value', 'longblob', 0),
    ('unit', 'longblob', 0),
    ('reference', 'longblob', 0),
    ('parsed', 'text', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'report_metrics'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'report_id') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'pos')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'primary key differs from protocol', NULL));
SELECT CONCAT('report_metrics: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [report_id, pos, code, name, value, unit, reference, parsed], indexes []
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND COLUMN_NAME = 'code'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `code` LONGBLOB NOT NULL AFTER `pos`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND COLUMN_NAME = 'name'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `name` LONGBLOB NOT NULL AFTER `code`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND COLUMN_NAME = 'value'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `value` LONGBLOB NOT NULL AFTER `name`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND COLUMN_NAME = 'unit'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `unit` LONGBLOB NOT NULL AFTER `value`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND COLUMN_NAME = 'reference'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `reference` LONGBLOB NOT NULL AFTER `unit`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'report_metrics' AND COLUMN_NAME = 'parsed'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `parsed` TEXT NOT NULL AFTER `reference`'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `report_metrics` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
