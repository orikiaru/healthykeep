-- oi-mysql-history-v1 [{"columns":[{"name":"member_id","sql":"BIGINT UNSIGNED","seq":0,"type":"uint64_t","json":false,"auto":false},{"name":"password_salt","sql":"VARBINARY(32)","seq":1,"type":"std::string","json":false,"auto":false},{"name":"password_hash","sql":"VARBINARY(128)","seq":2,"type":"std::string","json":false,"auto":false},{"name":"status","sql":"VARCHAR(16)","seq":3,"type":"std::string","json":false,"auto":false},{"name":"is_admin","sql":"TINYINT","seq":4,"type":"bool","json":false,"auto":false},{"name":"session_version","sql":"BIGINT UNSIGNED","seq":5,"type":"uint64_t","json":false,"auto":false}],"primary":["member_id"],"indexes":{}}]
-- oi-mysql-sha256 c14e7c655f5f187bd1840883956d94497ffae70657b393d34f38adc2eb1ccd17
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `accounts` (
    `member_id` BIGINT UNSIGNED NOT NULL,
    `password_salt` VARBINARY(32) NOT NULL,
    `password_hash` VARBINARY(128) NOT NULL,
    `status` VARCHAR(16) NOT NULL,
    `is_admin` TINYINT NOT NULL,
    `session_version` BIGINT UNSIGNED NOT NULL,
    PRIMARY KEY (`member_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('member_id', 'bigint unsigned', 0),
    ('password_salt', 'varbinary(32)', 0),
    ('password_hash', 'varbinary(128)', 0),
    ('status', 'varchar(16)', 0),
    ('is_admin', 'tinyint', 0),
    ('session_version', 'bigint unsigned', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'accounts'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'member_id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SELECT CONCAT('accounts: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [member_id, password_salt, password_hash, status, is_admin, session_version], indexes []
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND COLUMN_NAME = 'password_salt'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `password_salt` VARBINARY(32) NOT NULL AFTER `member_id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND COLUMN_NAME = 'password_hash'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `password_hash` VARBINARY(128) NOT NULL AFTER `password_salt`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND COLUMN_NAME = 'status'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `status` VARCHAR(16) NOT NULL AFTER `password_hash`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND COLUMN_NAME = 'is_admin'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `is_admin` TINYINT NOT NULL AFTER `status`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'accounts' AND COLUMN_NAME = 'session_version'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `session_version` BIGINT UNSIGNED NOT NULL AFTER `is_admin`'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `accounts` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
