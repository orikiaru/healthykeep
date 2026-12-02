-- oi-mysql-history-v1 [{"columns":[{"name":"member","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":false},{"name":"day","sql":"CHAR(10)","seq":1,"type":"std::string","json":false,"auto":false},{"name":"provider","sql":"VARBINARY(32)","seq":2,"type":"std::string","json":false,"auto":false},{"name":"importing","sql":"TINYINT","seq":3,"type":"bool","json":false,"auto":false},{"name":"count","sql":"INT UNSIGNED","seq":4,"type":"uint32_t","json":false,"auto":false}],"primary":["member","day","provider","importing"],"indexes":{}}]
-- oi-mysql-sha256 caae34db37b103224141b2693aaad903254a46a9ef61f6e74df6ee64a7aa2fdf
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `model_route_usage` (
    `member` BIGINT UNSIGNED NOT NULL,
    `day` CHAR(10) NOT NULL,
    `provider` VARBINARY(32) NOT NULL,
    `importing` TINYINT NOT NULL,
    `count` INT UNSIGNED NOT NULL,
    PRIMARY KEY (`member`, `day`, `provider`, `importing`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('member', 'bigint unsigned', 0),
    ('day', 'char(10)', 0),
    ('provider', 'varbinary(32)', 0),
    ('importing', 'tinyint', 0),
    ('count', 'int unsigned', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'model_route_usage'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_route_usage' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_route_usage' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_route_usage' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 4 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'day') OR (SEQ_IN_INDEX = 3 AND BINARY COLUMN_NAME = 'provider') OR (SEQ_IN_INDEX = 4 AND BINARY COLUMN_NAME = 'importing')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 4), 'primary key differs from protocol', NULL));
SELECT CONCAT('model_route_usage: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [member, day, provider, importing, count], indexes []
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_route_usage' AND COLUMN_NAME = 'count'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `count` INT UNSIGNED NOT NULL AFTER `importing`'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `model_route_usage` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
