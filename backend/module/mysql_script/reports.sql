-- oi-mysql-history-v1 [{"columns":[{"name":"id","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":true},{"name":"day","sql":"CHAR(10)","seq":1,"type":"std::string","json":false,"auto":false},{"name":"revision","sql":"INT UNSIGNED","seq":2,"type":"uint32_t","json":false,"auto":false},{"name":"sex","sql":"VARCHAR(8)","seq":5,"type":"std::string","json":false,"auto":false},{"name":"member","sql":"BIGINT UNSIGNED","seq":7,"type":"uint64_t","json":false,"auto":false}],"primary":["id"],"indexes":{"uq_member_day":{"unique":true,"columns":["member","day"]}}}]
-- oi-mysql-sha256 8b11df5d41196060c45eebaa68ee7777b69e5882cca7bd90d214757c72e579b3
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `reports` (
    `id` BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    `day` CHAR(10) NOT NULL,
    `revision` INT UNSIGNED NOT NULL,
    `sex` VARCHAR(8) NOT NULL,
    `member` BIGINT UNSIGNED NOT NULL,
    PRIMARY KEY (`id`),
    UNIQUE INDEX `uq_member_day` (`member`, `day`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('id', 'bigint unsigned', 1),
    ('day', 'char(10)', 0),
    ('revision', 'int unsigned', 0),
    ('sex', 'varchar(8)', 0),
    ('member', 'bigint unsigned', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'reports'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND INDEX_NAME = 'uq_member_day' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 2 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member') OR (SEQ_IN_INDEX = 2 AND BINARY COLUMN_NAME = 'day')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 2), 'index uq_member_day differs from protocol', NULL));
SELECT CONCAT('reports: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [id, day, revision, sex, member], indexes [uq_member_day]
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND COLUMN_NAME = 'day'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `day` CHAR(10) NOT NULL AFTER `id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND COLUMN_NAME = 'revision'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `revision` INT UNSIGNED NOT NULL AFTER `day`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND COLUMN_NAME = 'sex'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `sex` VARCHAR(8) NOT NULL AFTER `revision`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND COLUMN_NAME = 'member'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `member` BIGINT UNSIGNED NOT NULL AFTER `sex`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'reports' AND INDEX_NAME = 'uq_member_day'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD UNIQUE INDEX `uq_member_day` (`member`, `day`)'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `reports` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
