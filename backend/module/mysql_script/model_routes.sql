-- oi-mysql-history-v1 [{"columns":[{"name":"id","sql":"VARBINARY(32)","seq":0,"type":"std::string","json":false,"auto":false},{"name":"platform_url","sql":"VARBINARY(2048)","seq":1,"type":"std::string","json":false,"auto":false},{"name":"platform_model","sql":"VARBINARY(255)","seq":2,"type":"std::string","json":false,"auto":false},{"name":"personal_url","sql":"VARBINARY(2048)","seq":3,"type":"std::string","json":false,"auto":false},{"name":"personal_model","sql":"VARBINARY(255)","seq":4,"type":"std::string","json":false,"auto":false},{"name":"images","sql":"TINYINT","seq":5,"type":"bool","json":false,"auto":false},{"name":"pdf","sql":"TINYINT","seq":6,"type":"bool","json":false,"auto":false},{"name":"enabled","sql":"TINYINT","seq":7,"type":"bool","json":false,"auto":false},{"name":"revision","sql":"BIGINT UNSIGNED","seq":8,"type":"uint64_t","json":false,"auto":false},{"name":"source","sql":"VARCHAR(16)","seq":9,"type":"std::string","json":false,"auto":false},{"name":"id_fold","sql":"VARBINARY(32)","seq":10,"type":"std::string","json":false,"auto":false}],"primary":["id"],"indexes":{"uq_model_route_fold":{"unique":true,"columns":["id_fold"]}}}]
-- oi-mysql-sha256 73442c23f60179c42b05bedc8d82235ca370459d6d1e8bbf625fa4413ef48bce
-- Import into the target database with mysql. Keep this file under version control.
CREATE TABLE IF NOT EXISTS `model_routes` (
    `id` VARBINARY(32) NOT NULL,
    `platform_url` VARBINARY(2048) NOT NULL,
    `platform_model` VARBINARY(255) NOT NULL,
    `personal_url` VARBINARY(2048) NOT NULL,
    `personal_model` VARBINARY(255) NOT NULL,
    `images` TINYINT NOT NULL,
    `pdf` TINYINT NOT NULL,
    `enabled` TINYINT NOT NULL,
    `revision` BIGINT UNSIGNED NOT NULL,
    `source` VARCHAR(16) NOT NULL,
    `id_fold` VARBINARY(32) NOT NULL,
    PRIMARY KEY (`id`),
    UNIQUE INDEX `uq_model_route_fold` (`id_fold`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Validate existing definitions before executing any ALTER.
DROP TEMPORARY TABLE IF EXISTS _oi_expected_columns;
CREATE TEMPORARY TABLE _oi_expected_columns (name VARBINARY(64) PRIMARY KEY, sql_type VARCHAR(64), auto_id BOOL);
INSERT INTO _oi_expected_columns VALUES
    ('id', 'varbinary(32)', 0),
    ('platform_url', 'varbinary(2048)', 0),
    ('platform_model', 'varbinary(255)', 0),
    ('personal_url', 'varbinary(2048)', 0),
    ('personal_model', 'varbinary(255)', 0),
    ('images', 'tinyint', 0),
    ('pdf', 'tinyint', 0),
    ('enabled', 'tinyint', 0),
    ('revision', 'bigint unsigned', 0),
    ('source', 'varchar(16)', 0),
    ('id_fold', 'varbinary(32)', 0);
SET @oi_error = (SELECT CONCAT('column ', c.COLUMN_NAME, ' differs from protocol')
    FROM information_schema.COLUMNS c LEFT JOIN _oi_expected_columns e ON e.name = BINARY c.COLUMN_NAME
    WHERE c.TABLE_SCHEMA = DATABASE() AND c.TABLE_NAME = 'model_routes'
      AND (e.name IS NULL OR e.sql_type <> c.COLUMN_TYPE OR c.IS_NULLABLE <> 'NO'
           OR (e.auto_id AND c.EXTRA <> 'auto_increment')
           OR (NOT e.auto_id AND c.EXTRA NOT IN ('', 'DEFAULT_GENERATED'))) LIMIT 1);
DROP TEMPORARY TABLE _oi_expected_columns;
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND (TABLE_TYPE <> 'BASE TABLE' OR ENGINE <> 'InnoDB')), 'expected an InnoDB table', NULL));
SET @oi_error = COALESCE(@oi_error, IF(NOT EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND INDEX_NAME = 'PRIMARY') OR EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND INDEX_NAME = 'PRIMARY' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'id')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'primary key differs from protocol', NULL));
SET @oi_error = COALESCE(@oi_error, IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND INDEX_NAME = 'uq_model_route_fold' GROUP BY INDEX_NAME
        HAVING COUNT(*) <> 1 OR SUM(CASE WHEN ((SEQ_IN_INDEX = 1 AND BINARY COLUMN_NAME = 'id_fold')) AND NON_UNIQUE = 0
            AND SUB_PART IS NULL AND COLLATION = 'A' AND INDEX_TYPE = 'BTREE' AND IS_VISIBLE = 'YES'
            THEN 1 ELSE 0 END) <> 1), 'index uq_model_route_fold differs from protocol', NULL));
SELECT CONCAT('model_routes: ', @oi_error, '. Back up and rebuild the table manually.') AS migration_error WHERE @oi_error IS NOT NULL;
DROP TEMPORARY TABLE IF EXISTS _oi_migration_guard;
CREATE TEMPORARY TABLE _oi_migration_guard (issue VARCHAR(255), CHECK (issue IS NULL));
INSERT INTO _oi_migration_guard VALUES (@oi_error);
DROP TEMPORARY TABLE _oi_migration_guard;

-- Accumulate missing columns and indexes across versions, then apply one atomic InnoDB ALTER.
SET @oi_changes = NULL;
-- v1: columns [id, platform_url, platform_model, personal_url, personal_model, images, pdf, enabled, revision, source, id_fold], indexes [uq_model_route_fold]
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'platform_url'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `platform_url` VARBINARY(2048) NOT NULL AFTER `id`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'platform_model'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `platform_model` VARBINARY(255) NOT NULL AFTER `platform_url`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'personal_url'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `personal_url` VARBINARY(2048) NOT NULL AFTER `platform_model`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'personal_model'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `personal_model` VARBINARY(255) NOT NULL AFTER `personal_url`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'images'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `images` TINYINT NOT NULL AFTER `personal_model`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'pdf'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `pdf` TINYINT NOT NULL AFTER `images`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'enabled'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `enabled` TINYINT NOT NULL AFTER `pdf`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'revision'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `revision` BIGINT UNSIGNED NOT NULL AFTER `enabled`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'source'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `source` VARCHAR(16) NOT NULL AFTER `revision`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND COLUMN_NAME = 'id_fold'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD COLUMN `id_fold` VARBINARY(32) NOT NULL AFTER `source`'));
SET @oi_changes = IF(EXISTS (SELECT 1 FROM information_schema.STATISTICS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = 'model_routes' AND INDEX_NAME = 'uq_model_route_fold'),
    @oi_changes, CONCAT_WS(', ', @oi_changes, 'ADD UNIQUE INDEX `uq_model_route_fold` (`id_fold`)'));
SET @oi_sql = IF(@oi_error IS NULL AND @oi_changes IS NOT NULL,
    CONCAT('ALTER TABLE `model_routes` ', @oi_changes), 'DO 0');
PREPARE oi_migration FROM @oi_sql;
EXECUTE oi_migration;
DEALLOCATE PREPARE oi_migration;
